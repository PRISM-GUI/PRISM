#pragma once
// Shared preamble: the prism, nanobind and std includes, `nb`, and the namespace usings.

#include <nanobind/nanobind.h>   // first: Python.h sets the C library's feature macros
#include <prism/backends/settings_dir.hpp>
#include <deque>
#include <nanobind/stl/string.h>
#include <nanobind/stl/vector.h>
#include <nanobind/stl/function.h>
#include <nanobind/stl/optional.h>
#include <nanobind/stl/pair.h>
#include <nanobind/stl/tuple.h>

// Whether this thread holds the GIL.
#if defined(Py_LIMITED_API) && defined(_WIN32)
bool holds_gil();   // python/src/holds_gil_windows.cpp: python3.dll does not forward PyGILState_Check
#else
#ifdef Py_LIMITED_API
// The abi3 build sees only the stable ABI's headers, which leave PyGILState_Check out, though it
// is a documented public function every CPython since 3.4 exports. The glue needs it to know
// whether to release the GIL before waiting; PyGILState_Ensure would answer too, but must not run
// while the interpreter finalizes, where this one is safe. The wheels' abi3 audit allows it
// (scripts/abi3_audit.py).
extern "C" int PyGILState_Check(void);
#endif
inline bool holds_gil() { return PyGILState_Check() != 0; }
#endif

#include <prism/core/field.hpp>
#include <prism/render/image_decoder.hpp>
#include <prism/render/moving_picture.hpp>
#include <prism/core/shared.hpp>
#include <prism/core/channel.hpp>
#include <prism/core/logic_thread.hpp>
#include <prism/core/connection.hpp>
#include <prism/core/error_hub.hpp>
#include <prism/core/transaction.hpp>
#include <prism/app/model_app.hpp>
#include <prism/app/backend.hpp>
#include <prism/ui/delegate.hpp> // Slider<T>, Checkbox, Orientation — for BoundSliderValue/BoundCheckboxValue
#include <prism/delegates/form_delegates.hpp> // RadioGroup, SpinBox<T>, ProgressBar
#include <prism/widgets/plot.hpp>
#include <prism/ui/tree.hpp>

#include <prism/app/headless_window.hpp>
#include <algorithm>
#include <cstdint>
#include <atomic>
#include <chrono>
#include <condition_variable>
#include <functional>
#include <memory>
#include <mutex>
#include <map>
#include <optional>
#include <thread>
#include <type_traits>
#include <vector>

namespace nb = nanobind;
using namespace prism::core;
using namespace prism::app;
