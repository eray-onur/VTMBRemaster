# CPython 2.1.3 (PSF License, GPL-compatible), the version the game embeds
# (its interpreter is 2.1.2; 2.1.3 is the last bug-fix release of the same
# bytecode, magic 60202). Built as a static library for 64-bit compilers with
# OpenBL's own config.h and module table (cmake/python21/); the script host in
# src/script embeds it (docs/ARCHITECTURE.md, decision 3).

include(FetchContent)
FetchContent_Declare(python21
    URL https://www.python.org/ftp/python/2.1.3/Python-2.1.3.tgz
    URL_HASH SHA256=1bcb5bb587948bc38f36db60e15c376009c56c66570e563a08a82bf7f227afb9
    SOURCE_SUBDIR openbl-no-cmake)
FetchContent_MakeAvailable(python21)

set(_py ${python21_SOURCE_DIR})
add_library(openbl_python21 STATIC
    ${CMAKE_CURRENT_LIST_DIR}/python21/config.c
    ${CMAKE_CURRENT_LIST_DIR}/python21/getpath.c
    ${CMAKE_CURRENT_LIST_DIR}/python21/sigcheck.c
    ${CMAKE_CURRENT_LIST_DIR}/python21/stackcheck.c
    # Parser
    ${_py}/Parser/acceler.c
    ${_py}/Parser/bitset.c
    ${_py}/Parser/grammar1.c
    ${_py}/Parser/intrcheck.c
    ${_py}/Parser/listnode.c
    ${_py}/Parser/metagrammar.c
    ${_py}/Parser/myreadline.c
    ${_py}/Parser/node.c
    ${_py}/Parser/parser.c
    ${_py}/Parser/parsetok.c
    ${_py}/Parser/tokenizer.c
    # Objects
    ${_py}/Objects/abstract.c
    ${_py}/Objects/bufferobject.c
    ${_py}/Objects/cellobject.c
    ${_py}/Objects/classobject.c
    ${_py}/Objects/cobject.c
    ${_py}/Objects/complexobject.c
    ${_py}/Objects/dictobject.c
    ${_py}/Objects/fileobject.c
    ${_py}/Objects/floatobject.c
    ${_py}/Objects/frameobject.c
    ${_py}/Objects/funcobject.c
    ${_py}/Objects/intobject.c
    ${_py}/Objects/listobject.c
    ${_py}/Objects/longobject.c
    ${_py}/Objects/methodobject.c
    ${_py}/Objects/moduleobject.c
    ${_py}/Objects/object.c
    ${_py}/Objects/rangeobject.c
    ${_py}/Objects/sliceobject.c
    ${_py}/Objects/stringobject.c
    ${_py}/Objects/tupleobject.c
    ${_py}/Objects/typeobject.c
    ${_py}/Objects/unicodectype.c
    ${_py}/Objects/unicodeobject.c
    # Python
    ${_py}/Python/bltinmodule.c
    ${_py}/Python/ceval.c
    ${_py}/Python/codecs.c
    ${_py}/Python/compile.c
    ${_py}/Python/dynload_stub.c
    ${_py}/Python/errors.c
    ${_py}/Python/exceptions.c
    ${_py}/Python/frozen.c
    ${_py}/Python/future.c
    ${_py}/Python/getargs.c
    ${_py}/Python/getcompiler.c
    ${_py}/Python/getcopyright.c
    ${_py}/Python/getmtime.c
    ${_py}/Python/getplatform.c
    ${_py}/Python/getversion.c
    ${_py}/Python/graminit.c
    ${_py}/Python/import.c
    ${_py}/Python/importdl.c
    ${_py}/Python/marshal.c
    ${_py}/Python/modsupport.c
    ${_py}/Python/mystrtoul.c
    ${_py}/Python/pyfpe.c
    ${_py}/Python/pystate.c
    ${_py}/Python/pythonrun.c
    ${_py}/Python/structmember.c
    ${_py}/Python/symtable.c
    ${_py}/Python/sysmodule.c
    ${_py}/Python/traceback.c
    # Built-in modules (cmake/python21/config.c)
    ${_py}/Modules/_codecsmodule.c
    ${_py}/Modules/_weakref.c
    ${_py}/Modules/arraymodule.c
    ${_py}/Modules/binascii.c
    ${_py}/Modules/cPickle.c
    ${_py}/Modules/cStringIO.c
    ${_py}/Modules/cmathmodule.c
    ${_py}/Modules/errnomodule.c
    ${_py}/Modules/gcmodule.c
    ${_py}/Modules/getbuildinfo.c
    ${_py}/Modules/mathmodule.c
    ${_py}/Modules/md5c.c
    ${_py}/Modules/md5module.c
    ${_py}/Modules/newmodule.c
    ${_py}/Modules/operator.c
    ${_py}/Modules/shamodule.c
    ${_py}/Modules/stropmodule.c
    ${_py}/Modules/structmodule.c
    ${_py}/Modules/timemodule.c
    ${_py}/Modules/xreadlinesmodule.c)
# ceval.c asks sigcheck.c whether a script is to stop (python21/config.h).
set_source_files_properties(${_py}/Python/ceval.c PROPERTIES COMPILE_DEFINITIONS OPENBL_CHECKED_SCRIPTS)
# config.h comes first; Include/ holds the rest of the API.
target_include_directories(openbl_python21 SYSTEM PUBLIC ${CMAKE_CURRENT_LIST_DIR}/python21 ${_py}/Include)
if(MSVC)
    target_compile_definitions(openbl_python21 PRIVATE _CRT_SECURE_NO_WARNINGS _CRT_NONSTDC_NO_DEPRECATE)
    target_compile_options(openbl_python21 PRIVATE /W0)
    set_source_files_properties(${_py}/Modules/timemodule.c PROPERTIES
        COMPILE_OPTIONS "/FI${CMAKE_CURRENT_LIST_DIR}/python21/msvc_time.h")
    # python21/stackcheck.c replaces Python's stack check for 32-bit MSVC.
    set_source_files_properties(${_py}/Python/pythonrun.c PROPERTIES
        COMPILE_DEFINITIONS "PyOS_CheckStack=openbl_unused_msvc32_CheckStack")
else()
    target_compile_options(openbl_python21 PRIVATE -w -fno-strict-aliasing -fwrapv)
    find_package(Threads REQUIRED) # stackcheck.c reads the thread's stack bounds.
    target_link_libraries(openbl_python21 PUBLIC m Threads::Threads)
endif()
