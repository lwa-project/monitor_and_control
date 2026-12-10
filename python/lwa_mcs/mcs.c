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


static PyObject *send_sch_command(PyObject *self, PyObject *args, PyObject *kwds) {
    char *subsystem, *command;
    Py_buffer data = {0};
    bool is_text;
    PyObject *output;
    if(!PyArg_ParseTuple(args, "sss*", &subsystem, &command, &data)) {
        PyErr_Format(PyExc_RuntimeError, "Invalid parameters");
        goto fail;
    }
    is_text = PyUnicode_Check(data.obj);
    
    struct LWA_cmd_struct cmd; 

    struct timeval tv;  /* from sys/time.h; included via LWA_MCS.h */
    struct timezone tz;
    
    int sockfd, result;   
    struct sockaddr_in address; /* for network sockets */
    struct timeval timeout;      
    timeout.tv_sec = LWA_PTQ_TIMEOUT;
    timeout.tv_usec = 0;
    ssize_t recvd;
    
    sockfd = socket(             /* create socket */
                    AF_INET,     /* domain; network sockets */
                    SOCK_STREAM, /* type (TCP-like) */
                    0);          /* protocol (normally 0) */
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = inet_addr(LWA_IP_MSE);
    address.sin_port = htons(LWA_PORT_MSE);
    setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(struct timeval));
    setsockopt(sockfd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(struct timeval));
    
    /* connect socket to server's socket */
    result = connect( sockfd, (struct sockaddr *) &address, sizeof(address));
    if (result==-1) {
        close(sockfd);
        PyErr_Format(PyExc_RuntimeError, "MCS/sch - ms_exec does not appear to be running");
        goto fail;
    }

    memset(&cmd, 0, sizeof(struct LWA_cmd_struct));
    if ( !( cmd.sid = LWA_getsid(subsystem) ) ) {
        close(sockfd);
        PyErr_Format(PyExc_ValueError, "Invalid subsystem name");
        goto fail;
    }
    if ( !( cmd.cid = LWA_getcmd(command) ) ) {
        close(sockfd);
        PyErr_Format(PyExc_ValueError, "Invalid command name");
        goto fail;
    }
    if ( data.len > (LWA_CMD_STRUCT_DATA_FIELD_LENGTH - (is_text ? 1 : 0)) ) {
        close(sockfd);
        PyErr_Format(PyExc_ValueError, "Command argument is too long");
        goto fail;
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
    
    /* cleanup the buffer */
    PyBuffer_Release(&data);
    
    output = Py_BuildValue("(ii)", cmd.ref, cmd.bAccept);
    close(sockfd);
    return output;

fail:
    PyBuffer_Release(&data);
    return NULL;
}

PyDoc_STRVAR(send_sch_command_doc, \
"Given a subsystem name, command name, and a command data string, send the\n\
command to ms_exec for processing and return a two-element tuple of the command\n\
reference ID and whether or not it was accepted.");


static PyObject *read_mib_ip(
    PyObject *self, PyObject *args, PyObject *kwds) {
    char *subsystem, *label;
    PyObject *output;
    if(!PyArg_ParseTuple(args, "ss", &subsystem, &label)) {
        PyErr_Format(PyExc_RuntimeError, "Invalid parameters");
        goto fail;
    }
    
    struct LWA_mib_entry record;
    struct timeval tv;
    
    double ts;
    
    int sockfd, result;   
    struct sockaddr_in address; /* for network sockets */
    struct timeval timeout;      
    timeout.tv_sec = LWA_PTQ_TIMEOUT;
    timeout.tv_usec = 0;
    ssize_t recvd;
    
    sockfd = socket(             /* create socket */
                    AF_INET,     /* domain; network sockets */
                    SOCK_STREAM, /* type (TCP-like) */
                    0);          /* protocol (normally 0) */
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = inet_addr(LWA_IP_MSE);
    address.sin_port = htons(LWA_PORT_MSE2);
    setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(struct timeval));
    setsockopt(sockfd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(struct timeval));
    
    /* connect socket to server's socket */
    result = connect( sockfd, (struct sockaddr *) &address, sizeof(address));
    if (result==-1) {
        close(sockfd);
        PyErr_Format(PyExc_RuntimeError, "MCS/sch - ms_mdre_ip does not appear to be running");
        goto fail;
    }

    memset(&record, 0, sizeof(struct LWA_mib_entry));
    strcpy(record.ss, subsystem);
    strcpy(record.label, label);
    recvd = write(sockfd, &record, sizeof(struct LWA_mib_entry));
    if ( recvd != -1 ) {
        recvd = read(sockfd, &record, sizeof(struct LWA_mib_entry));
        if ( recvd != (ssize_t) sizeof(struct LWA_mib_entry)) {
            close(sockfd);
            PyErr_Format(PyExc_RuntimeError, "MCS/sch - failed to read MIB value");
            goto fail;
        }
    } else {
        close(sockfd);
        PyErr_Format(PyExc_RuntimeError, "MCS/sch - failed to request MIB value");
        goto fail;
    }
    
    tv = record.last_change;
    ts = tv.tv_sec + tv.tv_usec/1e6;
    output = Py_BuildValue("(y#f)", record.val, MIB_VAL_FIELD_LENGTH, ts);
    close(sockfd);
    return output;

fail:
    return NULL;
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
    PyObject *output;
    if(!PyArg_ParseTuple(args, "ss", &subsystem, &mib_label)) {
        PyErr_Format(PyExc_RuntimeError, "Invalid parameters");
        goto fail;
    }
    
    /* dbm-related variables */
    char dbm_filename[256];
    GDBM_FILE dbm_ptr;
    struct dbm_record record;
    datum datum_key;
    datum datum_data;
    
    char label[MIB_LABEL_FIELD_LENGTH];     /* this is the key for dbm */
    char key[MIB_LABEL_FIELD_LENGTH];
    struct timeval tv;  /* from sys/time.h; included via LWA_MCS.h */
    
    double ts;
    
    /* Go! */
    sprintf(dbm_filename, "%s/%s.gdb", LWA_SCH_SCP_DIR, subsystem);
    dbm_ptr = gdbm_open(dbm_filename, 0, GDBM_READER, 0, NULL);
    if (!dbm_ptr) {
        PyErr_Format(PyExc_ValueError, "Invalid subsystem name");
        goto fail;
    }
    
    sprintf(key, "%s", mib_label);
    datum_key.dptr = key;
    datum_key.dsize = strlen(key);
    datum_data = gdbm_fetch(dbm_ptr,datum_key);
    if (datum_data.dptr) {
        memcpy( &record, datum_data.dptr, datum_data.dsize );
        free(datum_data.dptr);
    } else {
        gdbm_close(dbm_ptr);
        PyErr_Format(PyExc_ValueError, "Invalid MIB label");
        goto fail;
    }
    tv = record.last_change;
    ts = tv.tv_sec + tv.tv_usec/1e6;
    
    output = Py_BuildValue("(yy#f)", record.type_dbm, record.val, MIB_VAL_FIELD_LENGTH, ts);
    gdbm_close(dbm_ptr);
    return output;
    
fail:
    return NULL;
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
    PyObject *output;
    if(!PyArg_ParseTuple(args, "ss", &command, &data)) {
        PyErr_Format(PyExc_RuntimeError, "Invalid parameters");
        goto fail;
    }
    
    struct me_cmd_struct cmd;
    
    int sockfd, result;   
    struct sockaddr_in address; /* for network sockets */
    struct timeval timeout;      
    timeout.tv_sec = LWA_PTQ_TIMEOUT;
    timeout.tv_usec = 0;
    ssize_t recvd;
    
    sockfd = socket(             /* create socket */
                    AF_INET,     /* domain; network sockets */
                    SOCK_STREAM, /* type (TCP-like) */
                    0);          /* protocol (normally 0) */
    address.sin_family = AF_INET;
    address.sin_addr.s_addr = inet_addr(LWA_IP_MEE);
    address.sin_port = htons(LWA_PORT_MEE);
    setsockopt(sockfd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(struct timeval));
    setsockopt(sockfd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(struct timeval));
    
    /* connect socket to server's socket */
    result = connect( sockfd, (struct sockaddr *) &address, sizeof(address));
    if (result==-1) {
        close(sockfd);
        PyErr_Format(PyExc_RuntimeError, "MCS/exec - me_exec does not appear to be running");
        goto fail;
    }
    
    memset(&cmd, 0, sizeof(struct me_cmd_struct));
    if( !strcmp("NUL", command) ) {
        cmd.cmd = ME_CMD_NUL;
    } else if( !strcmp("SHT", command) ) {
        cmd.cmd = ME_CMD_SHT;
    } else if( !strcmp("STP", command) ) {
        cmd.cmd = ME_CMD_STP;
    } else {
        close(sockfd);
        PyErr_Format(PyExc_ValueError, "Invalid command name");
        goto fail;
    }
    strcpy(cmd.args, data);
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
    close(sockfd);
    return output;

fail:
    return NULL;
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

PyMODINIT_FUNC PyInit__mcs(void) {
    PyObject *m, *all;
    
    Py_Initialize();

    // Module definitions and functions
    static struct PyModuleDef moduledef = { \
            PyModuleDef_HEAD_INIT, "_mcs", mcs_doc, -1, McsMethods, }; \
    m = PyModule_Create(&moduledef);
    if( m == NULL ) {
        return NULL;
    }
    
    // Version information
    PyModule_AddObject(m, "__version__", PyUnicode_FromString("0.5"));
    
    // Constants
    PyModule_AddObject(m, "MAX_NDR", PyLong_FromLong(ME_MAX_NDR));
    
    PyModule_AddObject(m, "SCH_PATH", PyUnicode_FromString(LWA_SCH_SCP_DIR));
    
    PyModule_AddObject(m, "MCS_TIMEOUT", PyLong_FromLong(LWA_PTQ_TIMEOUT));
    
    // Function listings
    all = PyList_New(0);
    PyList_Append(all, PyUnicode_FromString("MAX_NDR"));
    PyList_Append(all, PyUnicode_FromString("SCH_PATH"));
    PyList_Append(all, PyUnicode_FromString("MCS_TIMEOUT"));
    PyList_Append(all, PyUnicode_FromString("get_current_time"));
    PyList_Append(all, PyUnicode_FromString("send_sch_command"));
    PyList_Append(all, PyUnicode_FromString("read_mib_ip"));
    PyList_Append(all, PyUnicode_FromString("read_mib"));
    PyList_Append(all, PyUnicode_FromString("send_exec_command"));
    PyModule_AddObject(m, "__all__", all);

    return m;
}
