// Python.h first: it sets macros the C library headers read.
#include "Python.h"
#include "compile.h"
#include "eval.h"

#include "python_files.hpp"

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <cstring>

namespace openbl::script {

namespace {

using vfs::ScriptFiles;

ScriptFiles* g_files = nullptr;

char* cs(const char* s) { return const_cast<char*>(s); }

PyObject* none() {
    Py_INCREF(Py_None);
    return Py_None;
}

// Raises `type` (IOError or OSError) as Python does for what failed.
PyObject* raise(PyObject* type, ScriptFiles::Error error, const char* path) {
    using Error = ScriptFiles::Error;
    int code = EIO;
    const char* text = "Input/output error";
    switch (error) {
    case Error::NotFound: code = ENOENT, text = "No such file or directory"; break;
    case Error::Denied:
    case Error::IsFolder: code = EACCES, text = "Permission denied"; break; // Windows' for opening a folder.
    case Error::Exists: code = EEXIST, text = "File exists"; break;
    case Error::NotEmpty: code = ENOTEMPTY, text = "Directory not empty"; break;
    case Error::NotFolder: code = ENOTDIR, text = "Not a directory"; break;
    case Error::TooLarge: code = EFBIG, text = "File too large"; break;
    default: break;
    }
    if (PyObject* value = Py_BuildValue(cs("(iss)"), code, text, path)) {
        PyErr_SetObject(type, value);
        Py_DECREF(value);
    }
    return nullptr;
}

PyObject* no_access(PyObject* type) {
    PyErr_SetString(type, "OpenBL's scripts have no access to the file system here");
    return nullptr;
}

// ---------------------------------------------------------------------------
// A file as open() gives it: held whole in memory, and written whole when it
// is flushed, closed or let go, if it changed. Text files have \n line ends
// here and Windows' in the file, as the original's C library has them.

struct FileState {
    std::string name, mode;
    std::string data;
    std::size_t at = 0;
    bool readable = false, writable = false, append = false, text = true;
    bool changed = false, closed = false;
    int softspace = 0;
};

struct FileObject {
    PyObject_HEAD
    FileState* state;
};

PyTypeObject FileType;

FileState& state_of(PyObject* self) { return *reinterpret_cast<FileObject*>(self)->state; }

std::string to_disk(const FileState& f) {
    if (!f.text) {
        return f.data;
    }
    std::string out;
    out.reserve(f.data.size() + f.data.size() / 16);
    for (const char c : f.data) {
        if (c == '\n') {
            out += '\r';
        }
        out += c;
    }
    return out;
}

ScriptFiles::Error save(FileState& f) {
    if (!f.changed) {
        return ScriptFiles::Error::None;
    }
    f.changed = false;
    return g_files ? g_files->write(f.name, to_disk(f)) : ScriptFiles::Error::Denied;
}

// The state of an open file, or null with ValueError set, as Python's.
FileState* open_state(PyObject* self) {
    FileState& f = state_of(self);
    if (f.closed) {
        PyErr_SetString(PyExc_ValueError, "I/O operation on closed file");
        return nullptr;
    }
    return &f;
}

FileState* readable(PyObject* self) {
    FileState* f = open_state(self);
    if (f && !f->readable) {
        PyErr_SetString(PyExc_IOError, "File not open for reading");
        return nullptr;
    }
    return f;
}

FileState* writable(PyObject* self) {
    FileState* f = open_state(self);
    if (f && !f->writable) {
        PyErr_SetString(PyExc_IOError, "File not open for writing");
        return nullptr;
    }
    return f;
}

PyObject* take(FileState& f, std::size_t count) {
    const std::size_t at = std::min(f.at, f.data.size());
    count = std::min(count, f.data.size() - at);
    f.at = at + count;
    return PyString_FromStringAndSize(f.data.data() + at, static_cast<int>(count));
}

std::size_t line_length(const FileState& f, int most) {
    const std::size_t at = std::min(f.at, f.data.size());
    const std::size_t end = f.data.find('\n', at);
    const std::size_t length = (end == std::string::npos ? f.data.size() : end + 1) - at;
    return most < 0 ? length : std::min(length, static_cast<std::size_t>(most));
}

bool put(FileState& f, const char* text, std::size_t size) {
    if (f.append) {
        f.at = f.data.size();
    }
    if (f.at + size > ScriptFiles::kMaxFile) {
        raise(PyExc_IOError, ScriptFiles::Error::TooLarge, f.name.c_str());
        return false;
    }
    if (f.at > f.data.size()) {
        f.data.resize(f.at); // Sought past the end: zeros between.
    }
    f.data.replace(f.at, std::min(size, f.data.size() - f.at), text, size);
    f.at += size;
    f.changed = f.changed || size > 0;
    return true;
}

PyObject* file_read(PyObject* self, PyObject* args) {
    int count = -1;
    if (!PyArg_ParseTuple(args, cs("|i:read"), &count)) {
        return nullptr;
    }
    FileState* f = readable(self);
    return f ? take(*f, count < 0 ? std::string::npos : static_cast<std::size_t>(count)) : nullptr;
}

PyObject* file_readline(PyObject* self, PyObject* args) {
    int most = -1;
    if (!PyArg_ParseTuple(args, cs("|i:readline"), &most)) {
        return nullptr;
    }
    FileState* f = readable(self);
    return f ? take(*f, line_length(*f, most)) : nullptr;
}

PyObject* file_readlines(PyObject* self, PyObject* args) {
    int hint = 0;
    if (!PyArg_ParseTuple(args, cs("|i:readlines"), &hint)) {
        return nullptr;
    }
    FileState* f = readable(self);
    PyObject* list = f ? PyList_New(0) : nullptr;
    const std::size_t start = f ? f->at : 0;
    while (list && f->at < f->data.size() && (hint <= 0 || f->at - start < static_cast<std::size_t>(hint))) {
        PyObject* line = take(*f, line_length(*f, -1));
        if (!line || PyList_Append(list, line) < 0) {
            Py_XDECREF(line);
            Py_DECREF(list);
            return nullptr;
        }
        Py_DECREF(line);
    }
    return list;
}

PyObject* file_write(PyObject* self, PyObject* args) {
    char* text = nullptr;
    int size = 0;
    if (!PyArg_ParseTuple(args, cs("s#:write"), &text, &size)) {
        return nullptr;
    }
    FileState* f = writable(self);
    return f && put(*f, text, static_cast<std::size_t>(size)) ? none() : nullptr;
}

PyObject* file_writelines(PyObject* self, PyObject* args) {
    PyObject* lines = nullptr;
    if (!PyArg_ParseTuple(args, cs("O:writelines"), &lines)) {
        return nullptr;
    }
    if (!PySequence_Check(lines)) {
        PyErr_SetString(PyExc_TypeError, "writelines() requires sequence of strings");
        return nullptr;
    }
    if (!writable(self)) {
        return nullptr;
    }
    const int count = PySequence_Size(lines);
    for (int i = 0; i < count; ++i) {
        PyObject* line = PySequence_GetItem(lines, i);
        FileState* f = writable(self); // The sequence may be code, and close it.
        bool ok = false;
        if (line && f && PyString_Check(line)) {
            ok = put(*f, PyString_AsString(line), static_cast<std::size_t>(PyString_Size(line)));
        } else if (line && f) {
            PyErr_SetString(PyExc_TypeError, "writelines() requires sequence of strings");
        }
        Py_XDECREF(line);
        if (!ok) {
            return nullptr;
        }
    }
    return none();
}

PyObject* file_seek(PyObject* self, PyObject* args) {
    long offset = 0;
    int from = 0;
    if (!PyArg_ParseTuple(args, cs("l|i:seek"), &offset, &from)) {
        return nullptr;
    }
    FileState* f = open_state(self);
    if (!f) {
        return nullptr;
    }
    const long long to = offset + (from == 1   ? static_cast<long long>(f->at)
                                   : from == 2 ? static_cast<long long>(f->data.size())
                                               : 0);
    if (from < 0 || from > 2 || to < 0 || to > static_cast<long long>(ScriptFiles::kMaxFile)) {
        PyErr_SetString(PyExc_IOError, "Invalid argument");
        return nullptr;
    }
    f->at = static_cast<std::size_t>(to);
    return none();
}

PyObject* file_tell(PyObject* self, PyObject* args) {
    if (!PyArg_ParseTuple(args, cs(":tell"))) {
        return nullptr;
    }
    FileState* f = open_state(self);
    return f ? PyInt_FromLong(static_cast<long>(f->at)) : nullptr;
}

PyObject* file_truncate(PyObject* self, PyObject* args) {
    int size = -1;
    if (!PyArg_ParseTuple(args, cs("|i:truncate"), &size)) {
        return nullptr;
    }
    FileState* f = writable(self);
    if (!f) {
        return nullptr;
    }
    f->data.resize(std::min(f->data.size(), size < 0 ? f->at : static_cast<std::size_t>(size)));
    f->changed = true;
    return none();
}

PyObject* file_flush(PyObject* self, PyObject* args) {
    if (!PyArg_ParseTuple(args, cs(":flush"))) {
        return nullptr;
    }
    FileState* f = open_state(self);
    if (!f) {
        return nullptr;
    }
    const auto error = save(*f);
    return error == ScriptFiles::Error::None ? none() : raise(PyExc_IOError, error, f->name.c_str());
}

PyObject* file_close(PyObject* self, PyObject* args) {
    if (!PyArg_ParseTuple(args, cs(":close"))) {
        return nullptr;
    }
    FileState& f = state_of(self);
    if (f.closed) {
        return none();
    }
    f.closed = true;
    const auto error = save(f);
    std::string().swap(f.data);
    return error == ScriptFiles::Error::None ? none() : raise(PyExc_IOError, error, f.name.c_str());
}

PyObject* file_isatty(PyObject*, PyObject*) { return PyInt_FromLong(0); }

PyMethodDef file_methods[] = {
    {cs("read"), file_read, METH_VARARGS, nullptr},
    {cs("readline"), file_readline, METH_VARARGS, nullptr},
    {cs("readlines"), file_readlines, METH_VARARGS, nullptr},
    {cs("xreadlines"), file_readlines, METH_VARARGS, nullptr},
    {cs("write"), file_write, METH_VARARGS, nullptr},
    {cs("writelines"), file_writelines, METH_VARARGS, nullptr},
    {cs("seek"), file_seek, METH_VARARGS, nullptr},
    {cs("tell"), file_tell, METH_VARARGS, nullptr},
    {cs("truncate"), file_truncate, METH_VARARGS, nullptr},
    {cs("flush"), file_flush, METH_VARARGS, nullptr},
    {cs("close"), file_close, METH_VARARGS, nullptr},
    {cs("isatty"), file_isatty, METH_VARARGS, nullptr},
    {nullptr, nullptr, 0, nullptr},
};

PyObject* file_getattr(PyObject* self, char* name) {
    const FileState& f = state_of(self);
    if (std::strcmp(name, "softspace") == 0) {
        return PyInt_FromLong(f.softspace);
    }
    if (std::strcmp(name, "closed") == 0) {
        return PyInt_FromLong(f.closed);
    }
    if (std::strcmp(name, "name") == 0) {
        return PyString_FromString(f.name.c_str());
    }
    if (std::strcmp(name, "mode") == 0) {
        return PyString_FromString(f.mode.c_str());
    }
    return Py_FindMethod(file_methods, self, name);
}

int file_setattr(PyObject* self, char* name, PyObject* value) {
    if (std::strcmp(name, "softspace") == 0 && value) {
        state_of(self).softspace = static_cast<int>(PyInt_AsLong(value));
        return PyErr_Occurred() ? -1 : 0;
    }
    PyErr_SetString(PyExc_AttributeError, name);
    return -1;
}

void file_dealloc(PyObject* self) {
    FileState* f = reinterpret_cast<FileObject*>(self)->state;
    if (!f->closed) {
        save(*f);
    }
    delete f;
    PyObject_DEL(self);
}

PyObject* file_repr(PyObject* self) {
    const FileState& f = state_of(self);
    const std::string text = std::string("<") + (f.closed ? "closed" : "open") + " file '" + f.name + "', mode '" +
                             f.mode + "'>";
    return PyString_FromString(text.c_str());
}

PyObject* open_file(PyObject*, PyObject* args) {
    char* path = nullptr;
    char* mode = cs("r");
    int buffering = -1;
    if (!PyArg_ParseTuple(args, cs("s|si:open"), &path, &mode, &buffering)) {
        return nullptr;
    }
    if (!g_files) {
        return no_access(PyExc_IOError);
    }
    const std::string_view how(mode);
    if (how.empty() || std::string_view("rwa").find(how[0]) == std::string_view::npos) {
        PyErr_Format(PyExc_IOError, "invalid mode: %.50s", mode);
        return nullptr;
    }
    const bool both = how.find('+') != std::string_view::npos;
    FileState f;
    f.name = path;
    f.mode = mode;
    f.readable = how[0] == 'r' || both;
    f.writable = how[0] != 'r' || both;
    f.append = how[0] == 'a';
    f.text = how.find('b') == std::string_view::npos;
    if (f.writable) {
        if (const auto error = g_files->can_write(path); error != ScriptFiles::Error::None) {
            return raise(PyExc_IOError, error, path);
        }
    }
    if (how[0] != 'w') {
        const auto error = g_files->read(path, f.data);
        const bool fresh = f.append && error == ScriptFiles::Error::NotFound;
        if (error != ScriptFiles::Error::None && !fresh) {
            return raise(PyExc_IOError, error, path);
        }
        if (f.text) {
            std::size_t out = 0;
            for (std::size_t i = 0; i < f.data.size(); ++i) {
                if (f.data[i] != '\r' || i + 1 >= f.data.size() || f.data[i + 1] != '\n') {
                    f.data[out++] = f.data[i];
                }
            }
            f.data.resize(out);
        }
        f.changed = fresh;
    } else {
        f.changed = true;
    }
    if (f.changed) { // The file is there, empty, from now on.
        if (const auto error = save(f); error != ScriptFiles::Error::None) {
            return raise(PyExc_IOError, error, path);
        }
    }
    auto* object = PyObject_NEW(FileObject, &FileType);
    if (object) {
        object->state = new FileState(std::move(f));
    }
    return reinterpret_cast<PyObject*>(object);
}

// The code of a script's source; null with the exception set.
PyObject* compile_text(const std::string& source, const char* name) {
    if (source.find('\0') != std::string::npos) {
        PyErr_SetString(PyExc_TypeError, "expected source without null bytes");
        return nullptr;
    }
    return Py_CompileString(cs(unix_lines(source).c_str()), cs(name), Py_file_input);
}

PyObject* run_file(PyObject*, PyObject* args) {
    char* path = nullptr;
    PyObject* globals = Py_None;
    PyObject* locals = Py_None;
    if (!PyArg_ParseTuple(args, cs("s|O!O!:execfile"), &path, &PyDict_Type, &globals, &PyDict_Type, &locals)) {
        return nullptr;
    }
    if (!g_files) {
        return no_access(PyExc_IOError);
    }
    if (globals == Py_None) {
        globals = PyEval_GetGlobals();
        if (locals == Py_None) {
            locals = PyEval_GetLocals();
        }
    } else if (locals == Py_None) {
        locals = globals;
    }
    std::string source;
    if (const auto error = g_files->read(path, source); error != ScriptFiles::Error::None) {
        return raise(PyExc_IOError, error, path);
    }
    PyObject* code = compile_text(source, path);
    if (!code) {
        return nullptr;
    }
    if (!PyDict_GetItemString(globals, cs("__builtins__"))) {
        PyDict_SetItemString(globals, cs("__builtins__"), PyEval_GetBuiltins());
    }
    PyObject* result = PyEval_EvalCode(reinterpret_cast<PyCodeObject*>(code), globals, locals);
    Py_DECREF(code);
    return result;
}

// imp.load_source(name, path[, file]): the module `name` made from the
// file's text. Bloodlines Prelude II reads a character so, its file open and
// its path empty; the original's also leaves the compiled code beside it.
PyObject* load_source(PyObject*, PyObject* args) {
    char *name = nullptr, *path = nullptr;
    PyObject* file = nullptr;
    if (!PyArg_ParseTuple(args, cs("ss|O!:load_source"), &name, &path, &FileType, &file)) {
        return nullptr;
    }
    std::string source;
    if (file) {
        FileState* f = readable(file);
        if (!f) {
            return nullptr;
        }
        source = f->data.substr(std::min(f->at, f->data.size()));
        f->at = f->data.size();
    } else if (!g_files) {
        return no_access(PyExc_IOError);
    } else if (const auto error = g_files->read(path, source); error != ScriptFiles::Error::None) {
        return raise(PyExc_IOError, error, path);
    }
    PyObject* code = compile_text(source, *path ? path : name);
    if (!code) {
        return nullptr;
    }
    PyObject* module = PyImport_ExecCodeModule(name, code);
    Py_DECREF(code);
    return module;
}

PyObject* import_refused(PyObject*, PyObject*) {
    PyErr_SetString(PyExc_ImportError, "OpenBL's scripts import from the game's files alone");
    return nullptr;
}

PyMethodDef builtin_functions[] = {
    {cs("open"), open_file, METH_VARARGS, nullptr},
    {cs("execfile"), run_file, METH_VARARGS, nullptr},
};

PyMethodDef imp_functions[] = {
    {cs("load_source"), load_source, METH_VARARGS, nullptr},
    {cs("find_module"), import_refused, METH_VARARGS, nullptr},
    {cs("load_module"), import_refused, METH_VARARGS, nullptr},
    {cs("load_compiled"), import_refused, METH_VARARGS, nullptr},
    {cs("load_dynamic"), import_refused, METH_VARARGS, nullptr},
    {cs("load_package"), import_refused, METH_VARARGS, nullptr},
    {cs("load_resource"), import_refused, METH_VARARGS, nullptr},
    {cs("init_builtin"), import_refused, METH_VARARGS, nullptr},
    {cs("init_frozen"), import_refused, METH_VARARGS, nullptr},
};

// ---------------------------------------------------------------------------
// nt: Windows Python's file system module (the os module's back end), which
// the mods' fileutil.py and vamputil.py import. What has nothing to do with
// the folders' files (chdir, chmod, system) raises nt.error (OSError).

PyObject* nt_refused(PyObject*, PyObject*) {
    PyErr_SetString(PyExc_OSError, "OpenBL's scripts have no access to the system");
    return nullptr;
}

PyObject* nt_getcwd(PyObject*, PyObject* args) {
    if (!PyArg_ParseTuple(args, cs(":getcwd"))) {
        return nullptr;
    }
    return g_files ? PyString_FromString(std::string(ScriptFiles::kRoot).c_str()) : no_access(PyExc_OSError);
}

PyObject* nt_stat(PyObject*, PyObject* args) {
    char* path = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:stat"), &path)) {
        return nullptr;
    }
    if (!g_files) {
        return no_access(PyExc_OSError);
    }
    const auto info = g_files->stat(path);
    if (!info) {
        return raise(PyExc_OSError, ScriptFiles::Error::NotFound, path);
    }
    const int mode = (info->folder ? 0040777 : 0100444) | (info->writable ? 0222 : 0);
    const long time = static_cast<long>(info->modified);
    return Py_BuildValue(cs("(iiiiiiilll)"), mode, 0, 0, 1, 0, 0, static_cast<int>(std::min<std::uint64_t>(info->size, 0x7fffffff)),
                         time, time, time);
}

PyObject* nt_listdir(PyObject*, PyObject* args) {
    char* path = nullptr;
    if (!PyArg_ParseTuple(args, cs("s:listdir"), &path)) {
        return nullptr;
    }
    if (!g_files) {
        return no_access(PyExc_OSError);
    }
    const auto names = g_files->list(path);
    if (!names) {
        return raise(PyExc_OSError, ScriptFiles::Error::NotFound, path);
    }
    PyObject* list = PyList_New(0);
    for (const std::string& name : *names) {
        PyObject* s = list ? PyString_FromString(name.c_str()) : nullptr;
        if (!s || PyList_Append(list, s) < 0) {
            Py_XDECREF(s);
            Py_XDECREF(list);
            return nullptr;
        }
        Py_DECREF(s);
    }
    return list;
}

PyObject* nt_access(PyObject*, PyObject* args) {
    char* path = nullptr;
    int mode = 0;
    if (!PyArg_ParseTuple(args, cs("si:access"), &path, &mode)) {
        return nullptr;
    }
    if (!g_files) {
        return no_access(PyExc_OSError);
    }
    const auto info = g_files->stat(path);
    return PyInt_FromLong(info && ((mode & 2) == 0 || info->writable));
}

// The functions of one path that change something.
template <ScriptFiles::Error (ScriptFiles::*Function)(std::string_view)>
PyObject* nt_change(PyObject*, PyObject* args) {
    char* path = nullptr;
    int mode = 0; // mkdir's, which means nothing on Windows.
    if (!PyArg_ParseTuple(args, cs("s|i"), &path, &mode)) {
        return nullptr;
    }
    if (!g_files) {
        return no_access(PyExc_OSError);
    }
    const auto error = (g_files->*Function)(path);
    return error == ScriptFiles::Error::None ? none() : raise(PyExc_OSError, error, path);
}

PyObject* nt_rename(PyObject*, PyObject* args) {
    char *from = nullptr, *to = nullptr;
    if (!PyArg_ParseTuple(args, cs("ss:rename"), &from, &to)) {
        return nullptr;
    }
    if (!g_files) {
        return no_access(PyExc_OSError);
    }
    const auto error = g_files->rename(from, to);
    return error == ScriptFiles::Error::None ? none() : raise(PyExc_OSError, error, from);
}

PyMethodDef nt_functions[] = {
    {cs("getcwd"), nt_getcwd, METH_VARARGS, nullptr},
    {cs("stat"), nt_stat, METH_VARARGS, nullptr},
    {cs("listdir"), nt_listdir, METH_VARARGS, nullptr},
    {cs("access"), nt_access, METH_VARARGS, nullptr},
    {cs("mkdir"), nt_change<&ScriptFiles::make_folder>, METH_VARARGS, nullptr},
    {cs("rmdir"), nt_change<&ScriptFiles::remove_folder>, METH_VARARGS, nullptr},
    {cs("unlink"), nt_change<&ScriptFiles::remove>, METH_VARARGS, nullptr},
    {cs("remove"), nt_change<&ScriptFiles::remove>, METH_VARARGS, nullptr},
    {cs("rename"), nt_rename, METH_VARARGS, nullptr},
    {cs("chdir"), nt_refused, METH_VARARGS, nullptr},
    {cs("chmod"), nt_refused, METH_VARARGS, nullptr},
    {cs("system"), nt_refused, METH_VARARGS, nullptr},
    {nullptr, nullptr, 0, nullptr},
};

// Puts functions in a built-in module, and has Python keep the module so:
// reload(), or an import once it is out of sys.modules, copies what is kept.
template <std::size_t N> void set_functions(PyObject* module, PyMethodDef (&functions)[N]) {
    PyObject* dict = PyModule_GetDict(module);
    for (PyMethodDef& def : functions) {
        PyObject* function = PyCFunction_New(&def, nullptr);
        PyDict_SetItemString(dict, def.ml_name, function);
        Py_XDECREF(function);
    }
    char* name = PyModule_GetName(module);
    if (!name || !_PyImport_FixupExtension(name, name)) {
        PyErr_Clear();
    }
}

} // namespace

void install_files(ScriptFiles* files) {
    g_files = files;
    std::memset(&FileType, 0, sizeof(FileType));
    FileType.ob_refcnt = 1;
    FileType.ob_type = &PyType_Type;
    FileType.tp_name = cs("file");
    FileType.tp_basicsize = sizeof(FileObject);
    FileType.tp_dealloc = file_dealloc;
    FileType.tp_getattr = file_getattr;
    FileType.tp_setattr = file_setattr;
    FileType.tp_repr = file_repr;
    FileType.tp_flags = Py_TPFLAGS_DEFAULT;

    if (PyObject* builtins = PyImport_ImportModule(cs("__builtin__"))) {
        set_functions(builtins, builtin_functions);
        Py_DECREF(builtins);
    }
    if (PyObject* imp = PyImport_ImportModule(cs("imp"))) {
        set_functions(imp, imp_functions);
        Py_DECREF(imp);
    } else {
        PyErr_Clear();
    }
    PyObject* nt = Py_InitModule4(cs("nt"), nt_functions, cs("The files of the game's and the mods' folders."),
                                  nullptr, PYTHON_API_VERSION);
    if (!nt) {
        return;
    }
    Py_INCREF(PyExc_OSError);
    PyModule_AddObject(nt, cs("error"), PyExc_OSError);
    PyModule_AddIntConstant(nt, cs("F_OK"), 0);
    PyModule_AddIntConstant(nt, cs("X_OK"), 1);
    PyModule_AddIntConstant(nt, cs("W_OK"), 2);
    PyModule_AddIntConstant(nt, cs("R_OK"), 4);
}

std::string unix_lines(std::string_view text) {
    std::string out;
    out.reserve(text.size() + 1);
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '\r') {
            out += '\n';
            if (i + 1 < text.size() && text[i + 1] == '\n') {
                ++i;
            }
        } else {
            out += text[i];
        }
    }
    if (out.empty() || out.back() != '\n') {
        out += '\n';
    }
    return out;
}

} // namespace openbl::script
