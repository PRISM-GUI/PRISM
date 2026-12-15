// holds_gil() for the abi3 module on Windows. The module links python3.dll, which forwards the
// stable ABI only, and PyGILState_Check is not in it (common.hpp says why the glue needs it). It
// is taken from the versioned DLL (python312.dll, ...) that implements Py_IsInitialized: the
// loader resolved that import to it.
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <Python.h>

namespace {

using GilCheck = int (*)();

GilCheck find_gil_check() {
    HMODULE python = nullptr;
    GetModuleHandleExW(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                       reinterpret_cast<LPCWSTR>(&Py_IsInitialized), &python);
    return reinterpret_cast<GilCheck>(GetProcAddress(python, "PyGILState_Check"));
}

} // namespace

bool holds_gil() {
    static const GilCheck check = find_gil_check();
    return check() != 0;
}
