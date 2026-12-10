#define PY_SSIZE_T_CLEAN
#include "Python.h"
#include "mcs.h"
#include "me.h"

#include <stdio.h>
#include <stdbool.h>
#include <gdbm.h>
#include <sys/socket.h>
#include <netinet/in.h> /* for network sockets */
#include <arpa/inet.h>  /* for network sockets */


static PyObject *get_current_time(PyObject *self, PyObject *args, PyObject *kwds) {
    long int mjd, mpm;
    if(!PyArg_ParseTuple(args, "", NULL)) {
        PyErr_Format(PyExc_RuntimeError, "Invalid parameters");
        goto fail;
    }
    
    LWA_time(&mjd, &mpm);
    
    return Py_BuildValue("(ii)", mjd, mpm);
    
fail:
    return NULL;
}

PyDoc_STRVAR(get_current_time_doc, \
"Get the current time as two-element tuple of MJD and MPM");


/*
  Open a TCP connection to the given IP address and port, with send and
  receive timeouts of LWA_PTQ_TIMEOUT seconds.  Returns the connected socket
  or, on failure, -1 with a Python exception set.  `errmsg` is the message
  for the RuntimeError raised if the connection is refused.
*/

static int connect_to(const char *ip, int port, const char *errmsg) {
    int sockfd;
    struct sockaddr_in address; /* for network sockets */
    struct timeval timeout;
    timeout.tv_sec = LWA_PTQ_TIMEOUT;
    timeout.tv_usec = 0;
    
    sockfd = socket(             /* create socket */
                    AF_INET,     /* domain; network sockets */
                    SOCK_STREAM, /* type (TCP-like) */
                    0);          /* protocol (normally 0) */
    if( sockfd == -1 ) {
        PyErr_SetFromErrno(PyExc_OSError);
        return -1;
    }
    
    memset(&address, 0, sizeof(address));
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = inet_addr(ip);
    address.sin_port = htons(port);
    setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(struct timeval));
    setsockopt(sockfd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(struct timeval));
    
    /* connect socket to server's socket */
    if( connect(sockfd, (struct sockaddr *) &address, sizeof(address)) == -1 ) {
        close(sockfd);
        PyErr_Format(PyExc_RuntimeError, "%s", errmsg);
        return -1;
    }
    
    return sockfd;
}


static PyObject *send_sch_command(PyObject *self, PyObject *args, PyObject *kwds) {
    char *subsystem, *command;
    Py_buffer data = {0};
    bool is_text;
    int sockfd = -1;
    PyObject *output = NULL;
    if(!PyArg_ParseTuple(args, "sss*", &subsystem, &command, &data)) {
        PyErr_Format(PyExc_RuntimeError, "Invalid parameters");
        goto cleanup;
    }
    is_text = PyUnicode_Check(data.obj);
    
    struct LWA_cmd_struct cmd;
    struct timezone tz;
    ssize_t recvd;
    
    /* validate the command before connecting */
    memset(&cmd, 0, sizeof(struct LWA_cmd_struct));
    if ( !( cmd.sid = LWA_getsid(subsystem) ) ) {
        PyErr_Format(PyExc_ValueError, "Invalid subsystem name");
        goto cleanup;
    }
    if ( !( cmd.cid = LWA_getcmd(command) ) ) {
        PyErr_Format(PyExc_ValueError, "Invalid command name");
        goto cleanup;
    }
    if ( data.len > (LWA_CMD_STRUCT_DATA_FIELD_LENGTH - (is_text ? 1 : 0)) ) {
        PyErr_Format(PyExc_ValueError, "Command argument is too long");
        goto cleanup;
    }
    
    sockfd = connect_to(LWA_IP_MSE, LWA_PORT_MSE,
                        "MCS/sch - ms_exec does not appear to be running");
    if( sockfd == -1 ) {
        goto cleanup;
    }
    
    gettimeofday(&cmd.tv, &tz);
    memcpy(cmd.data, data.buf, data.len); /* changed in reply */
    cmd.datalen = is_text ? -1 : (int) data.len;
    recvd = write(sockfd, &cmd, sizeof(struct LWA_cmd_struct));
    if ( recvd != -1 ) {
        recvd = read(sockfd, &cmd, sizeof(struct LWA_cmd_struct));
        if( recvd != (ssize_t) sizeof(struct LWA_cmd_struct)) {
          cmd.ref = 0;
          cmd.bAccept = 0;
        }
    } else {
        cmd.ref = 0;
        cmd.bAccept = 0;
    }
    
    output = Py_BuildValue("(ii)", cmd.ref, cmd.bAccept);
    
cleanup:
    if( sockfd != -1 ) {
        close(sockfd);
    }
    PyBuffer_Release(&data);
    return output;
}

PyDoc_STRVAR(send_sch_command_doc, \
"Given a subsystem name, command name, and a command data string, send the\n\
command to ms_exec for processing and return a two-element tuple of the command\n\
reference ID and whether or not it was accepted.");


static PyObject *read_mib_ip(PyObject *self, PyObject *args, PyObject *kwds) {
    char *subsystem, *label;
    int sockfd = -1;
    PyObject *output = NULL;
    if(!PyArg_ParseTuple(args, "ss", &subsystem, &label)) {
        PyErr_Format(PyExc_RuntimeError, "Invalid parameters");
        goto cleanup;
    }
    
    struct LWA_mib_entry record;
    struct timeval tv;
    double ts;
    ssize_t recvd;
    
    sockfd = connect_to(LWA_IP_MSE, LWA_PORT_MSE2,
                        "MCS/sch - ms_mdre_ip does not appear to be running");
    if( sockfd == -1 ) {
        goto cleanup;
    }
    
    memset(&record, 0, sizeof(struct LWA_mib_entry));
    strcpy(record.ss, subsystem);
    strcpy(record.label, label);
    recvd = write(sockfd, &record, sizeof(struct LWA_mib_entry));
    if ( recvd != -1 ) {
        recvd = read(sockfd, &record, sizeof(struct LWA_mib_entry));
        if ( recvd != (ssize_t) sizeof(struct LWA_mib_entry)) {
            PyErr_Format(PyExc_RuntimeError, "MCS/sch - failed to read MIB value");
            goto cleanup;
        }
    } else {
        PyErr_Format(PyExc_RuntimeError, "MCS/sch - failed to request MIB value");
        goto cleanup;
    }
    
    tv = record.last_change;
    ts = tv.tv_sec + tv.tv_usec/1e6;
    output = Py_BuildValue("(y#f)", record.val, MIB_VAL_FIELD_LENGTH, ts);
    
cleanup:
    if( sockfd != -1 ) {
        close(sockfd);
    }
    return output;
}

PyDoc_STRVAR(read_mib_ip_doc, \
"Given a subsystem name and a MIB label, read the MIB from the ms_mdre_ip\n\
interface and return a two-element tuple of the undecoded value itself,\n\
and the timestamp of when the value was last updated.\n\
\n\
.. note:\n\
    The value itself may be null padded");


static PyObject *read_mib(PyObject *self, PyObject *args, PyObject *kwds) {
    char *subsystem, *mib_label;
    GDBM_FILE dbm_ptr = NULL;
    PyObject *output = NULL;
    if(!PyArg_ParseTuple(args, "ss", &subsystem, &mib_label)) {
        PyErr_Format(PyExc_RuntimeError, "Invalid parameters");
        goto cleanup;
    }
    
    /* dbm-related variables */
    char dbm_filename[256];
    struct dbm_record record;
    datum datum_key;
    datum datum_data;
    
    char key[MIB_LABEL_FIELD_LENGTH];
    struct timeval tv;  /* from sys/time.h; included via LWA_MCS.h */
    
    double ts;
    
    /* Go! */
    sprintf(dbm_filename, "%s/%s.gdb", LWA_SCH_SCP_DIR, subsystem);
    dbm_ptr = gdbm_open(dbm_filename, 0, GDBM_READER, 0, NULL);
    if (!dbm_ptr) {
        PyErr_Format(PyExc_ValueError, "Invalid subsystem name");
        goto cleanup;
    }
    
    sprintf(key, "%s", mib_label);
    datum_key.dptr = key;
    datum_key.dsize = strlen(key);
    datum_data = gdbm_fetch(dbm_ptr,datum_key);
    if (datum_data.dptr) {
        memcpy( &record, datum_data.dptr, datum_data.dsize );
        free(datum_data.dptr);
    } else {
        PyErr_Format(PyExc_ValueError, "Invalid MIB label");
        goto cleanup;
    }
    tv = record.last_change;
    ts = tv.tv_sec + tv.tv_usec/1e6;

    output = Py_BuildValue("(yy#f)", record.type_dbm, record.val, MIB_VAL_FIELD_LENGTH, ts);
    
cleanup:
    if( dbm_ptr ) {
        gdbm_close(dbm_ptr);
    }
    return output;
}

PyDoc_STRVAR(read_mib_doc, \
"Given a subsystem name and a MIB label, read the MIB from disk and\n\
and return a three-element tuple of the value encoding, the undecoded\n\
value itself, and the timestamp of when the value was last updated.\n\
\n\
.. note:\n\
    The value itself may be null padded");


static PyObject *send_exec_command(PyObject *self, PyObject *args, PyObject *kwds) {
    char *command, *data;
    int status;
    int sockfd = -1;
    PyObject *output = NULL;
    if(!PyArg_ParseTuple(args, "ss", &command, &data)) {
        PyErr_Format(PyExc_RuntimeError, "Invalid parameters");
        goto cleanup;
    }
    
    struct me_cmd_struct cmd;
    ssize_t recvd;
    
    /* validate the command before connecting */
    memset(&cmd, 0, sizeof(struct me_cmd_struct));
    if( !strcmp("NUL", command) ) {
        cmd.cmd = ME_CMD_NUL;
    } else if( !strcmp("SHT", command) ) {
        cmd.cmd = ME_CMD_SHT;
    } else if( !strcmp("STP", command) ) {
        cmd.cmd = ME_CMD_STP;
    } else {
        PyErr_Format(PyExc_ValueError, "Invalid command name");
        goto cleanup;
    }
    strcpy(cmd.args, data);
    
    sockfd = connect_to(LWA_IP_MEE, LWA_PORT_MEE,
                        "MCS/exec - me_exec does not appear to be running");
    if( sockfd == -1 ) {
        goto cleanup;
    }
    
    recvd = write(sockfd, &cmd, sizeof(struct me_cmd_struct));
    if ( recvd != -1 ) {
        recvd = read(sockfd, &cmd, sizeof(struct me_cmd_struct));
        if ( recvd != (ssize_t) sizeof(struct me_cmd_struct) ) {
            cmd.cmd = -1;
        }
    } else {
        cmd.cmd = -1;
    }
    
    status = 1;
    if( cmd.cmd < ME_CMD_NUL ) {
        status = 0;
    }
    output = Py_BuildValue("i", status);
    
cleanup:
    if( sockfd != -1 ) {
        close(sockfd);
    }
    return output;
}

PyDoc_STRVAR(send_exec_command_doc, \
"Given an MCS/exec command name and command argument data, send the command\n\
to me_exec for processing and return whether or not the command was accepted.");


/*
  Module Setup - Function Definitions and Documentation
*/

static PyMethodDef McsMethods[] = {
    {"get_current_time",  (PyCFunction) get_current_time,  METH_VARARGS, get_current_time_doc },
    {"send_sch_command",  (PyCFunction) send_sch_command,  METH_VARARGS, send_sch_command_doc },
    {"read_mib_ip",       (PyCFunction) read_mib_ip,       METH_VARARGS, read_mib_ip_doc      },
    {"read_mib",          (PyCFunction) read_mib,          METH_VARARGS, read_mib_doc         },
    {"send_exec_command", (PyCFunction) send_exec_command, METH_VARARGS, send_exec_command_doc},
    {NULL,                NULL,                            0,            NULL                 }
};

PyDoc_STRVAR(mcs_doc, \
"Configuration information and basic functions for the LWA-MCS system");


/*
  Module Setup - Initialization
*/

static int mcs_exec(PyObject *module) {
    // Version information
    PyModule_AddObject(module, "__version__", PyUnicode_FromString("0.5.0"));
    
    // Constants
    PyModule_AddObject(module, "MAX_NDR", PyLong_FromLong(ME_MAX_NDR));
    PyModule_AddObject(module, "SCH_PATH", PyUnicode_FromString(LWA_SCH_SCP_DIR));
    PyModule_AddObject(module, "MCS_TIMEOUT", PyLong_FromLong(LWA_PTQ_TIMEOUT));
    
    // Function listings
    PyObject *all = PyList_New(0);
    PyList_Append(all, PyUnicode_FromString("MAX_NDR"));
    PyList_Append(all, PyUnicode_FromString("SCH_PATH"));
    PyList_Append(all, PyUnicode_FromString("MCS_TIMEOUT"));
    PyList_Append(all, PyUnicode_FromString("get_current_time"));
    PyList_Append(all, PyUnicode_FromString("send_sch_command"));
    PyList_Append(all, PyUnicode_FromString("read_mib_ip"));
    PyList_Append(all, PyUnicode_FromString("read_mib"));
    PyList_Append(all, PyUnicode_FromString("send_exec_command"));
    PyModule_AddObject(module, "__all__", all);
    return 0;
}

static PyModuleDef_Slot mcs_slots[] = {
    {Py_mod_exec, (void *)&mcs_exec},
    {0,           NULL}
};

static PyModuleDef mcs_def = {
    PyModuleDef_HEAD_INIT,    /* m_base */
    "_mcs",                   /* m_name */
    mcs_doc,                  /* m_doc */
    0,                        /* m_size */
    McsMethods,               /* m_methods */
    mcs_slots,                /* m_slots */
    NULL,                     /* m_traverse */
    NULL,                     /* m_clear */
    NULL,                     /* m_free */
};

PyMODINIT_FUNC PyInit__mcs(void) {
    return PyModuleDef_Init(&mcs_def);
}
