py_mod = import('python')
python3 = py_mod.find_installation('python3', pure : false, required : false)
if python3.found()
  nanobind_dep = dependency('nanobind', fallback : ['nanobind', 'nanobind_dep'], required : false)
  if nanobind_dep.found()
    fs = import('fs')
    # Copy pure-python sources to builddir so PYTHONPATH=builddir works like in Sciqlop-cache
    fs.copyfile('__init__.py', '__init__.py')

    if meson.get_compiler('cpp').get_id() == 'msvc'
      prism_cpp_args = ['/bigobj']
      # nanobind's dependency carries the Python library for this version (python312.lib). Meson
      # swaps in python3.lib for a limited-API module only on the Python dependency passed to
      # extension_module itself, so the nested one would tie the abi3 wheel to one CPython (and
      # the link fails: python3.lib, asked for by pyconfig.h, has no library path). Keep
      # nanobind's headers, sources and flags; the Python library comes from the dependency below.
      nanobind_dep = nanobind_dep.partial_dependency(compile_args : true, includes : true, sources : true)
    else
      prism_cpp_args = []
    endif

    # Never link the C++ runtime statically into the extension: the prism shared libs it
    # loads (software-backend, fmt) use the shared libstdc++, and two runtimes in one
    # process abort in std::ios_base::Init ("pointer being freed was not allocated").
    prism_link_args = []

    # Markdown: the one source compiled into the extension beside the static cmark-gfm, so a wheel
    # carries no prism-markdown library of its own.
    python_markdown = []
    python_markdown_deps = []
    if prism_markdown_dep.found()
      python_markdown = prism_markdown_sources
      python_markdown_deps = [cmark_dep.as_system('system')]
      prism_cpp_args += ['-DPRISM_PYTHON_MARKDOWN']
    endif

    # Syntax definitions: prism-syntax linked in statically, as src/meson.build builds it. Without
    # it, has_syntax is False and the syntax functions raise, as document(markdown=True) does.
    python_syntax_deps = []
    if prism_syntax_dep.found()
      python_syntax_deps = [prism_syntax_dep]
      prism_cpp_args += ['-DPRISM_PYTHON_SYNTAX']
    endif

    # The terminal: prism-terminal and Ghostty's engine linked in statically (on Windows the engine is a DLL); without them,
    # has_terminal is False and prism.terminal() raises.
    python_terminal_deps = []
    if prism_terminal_dep.found()
      python_terminal_deps = [prism_terminal_dep]
      prism_cpp_args += ['-DPRISM_PYTHON_TERMINAL']
      if host_machine.system() == 'windows'
        # Python looks for an extension's DLLs beside it, not on PATH.
        fs.copyfile(ghostty_vt_windows.get_variable('ghostty_vt_dll')[0], 'ghostty-vt.dll')
      endif
    endif

    # The stable ABI from 3.12 (nanobind's floor): one abi3 wheel per platform serves every later
    # CPython. A free-threaded interpreter has no stable ABI, so it gets its own build.
    prism_limited_api = python3.get_variable('Py_GIL_DISABLED', 0) == 0 ? '3.12' : ''
    python_holds_gil = host_machine.system() == 'windows' and prism_limited_api != '' and get_option('python.allow_limited_api') ? ['../src/holds_gil_windows.cpp'] : []

    _prism_ext = python3.extension_module('_prism_ext',
      '../src/prism_ext.cpp', '../src/bind_handles.cpp', '../src/bind_documents.cpp',
      '../src/bind_view.cpp', '../src/bind_model.cpp', python_markdown, python_holds_gil,
      dependencies : [prism_dep, prism_raster_dep, nanobind_dep, python3.dependency()] + python_markdown_deps + python_syntax_deps + python_terminal_deps,
      link_args : prism_link_args,
      cpp_args : prism_cpp_args,
      subdir : 'prism',
      limited_api : prism_limited_api,
      install : true,
      override_options : ['werror=false', 'warning_level=0'],
    )

    python3.install_sources('__init__.py', pure : false, subdir : 'prism')
    # Fonts as package data: found next to __init__.py whatever the install layout (venv,
    # --user, conda, any OS) -- see _bundled_fonts() in __init__.py.
    install_data(bundled_font_files, install_dir : python3.get_install_dir() / 'prism' / 'fonts',
                 install_tag : 'python-runtime')

    # Project templates as package data (prism.project_template_dir()): copier.yml and templates/,
    # file names with their Jinja intact. Copied by hand into builddir/python/prism, as __init__.py
    # is, so PYTHONPATH=builddir/python finds them; install_subdir puts the same tree in the wheel.
    prism_templates_root = meson.project_source_root()
    custom_target('project_templates',
      output : 'project_templates',
      command : [python3, '-c',
        'import shutil, sys; shutil.rmtree(sys.argv[3], ignore_errors=True); shutil.copytree(sys.argv[1], sys.argv[3] + "/templates", dirs_exist_ok=True); shutil.copy(sys.argv[2], sys.argv[3])',
        prism_templates_root / 'templates', prism_templates_root / 'copier.yml',
        meson.current_build_dir() / 'project_templates'],
      build_by_default : true,
      build_always_stale : true,
    )
    install_subdir('../../templates', install_dir : python3.get_install_dir() / 'prism' / 'project_templates',
                   install_tag : 'python-runtime')
    install_data('../../copier.yml', install_dir : python3.get_install_dir() / 'prism' / 'project_templates',
                 install_tag : 'python-runtime')

    # Python binding tests — part of `meson test` so WTF doesn't happen again.
    # Runs pytest against the source test file with PYTHONPATH pointing at
    # the just-built extension in builddir/python.
    python_bindings_env = ['PYTHONPATH=' + meson.project_build_root() / 'python']
    sanitize = get_option('b_sanitize')
    if sanitize.contains('address')
      # Loading a sanitized extension into an unsanitized CPython needs libasan
      # preloaded first; detect_leaks=0 keeps CPython's own allocations (which
      # LeakSanitizer can't unwind through the interpreter for) out of the report.
      # Resolved via ldconfig, not `gcc -print-file-name=libasan.so`: on some distros
      # (observed on Fedora 45) that command returns a GNU ld linker script
      # ("INPUT ( /usr/lib64/libasan.so.8.0.0 )"), not the actual ELF shared object,
      # which LD_PRELOAD then refuses to load ("file too short"). ldconfig's cache
      # always names the real runtime .so and works the same way on Ubuntu (CI).
      # `set -o pipefail` (bash, not sh — dash doesn't support it) + the empty-stdout
      # check make this fail loudly at configure time instead of silently proceeding
      # with an empty LD_PRELOAD (grep's exit code would otherwise be masked by awk's).
      # No `grep -m1`/`head`: closing the pipe early gives ldconfig SIGPIPE, which
      # pipefail then reports as a failure (seen on Ubuntu CI); awk picks the first line.
      libasan = run_command('bash', '-c', 'set -o pipefail; ldconfig -p | grep "libasan\.so" | awk \'NR==1{print $NF}\'', check : true).stdout().strip()
      if libasan == ''
        error('libasan.so not found via ldconfig -p; needed for LD_PRELOAD under b_sanitize=address')
      endif
      # libstdc++ is preloaded too: CPython does not link it, and a libasan built with
      # --as-needed (Ubuntu) has no dependency on it either, so ASan's __cxa_throw
      # interceptor never resolves the real one and the first C++ exception dies with
      # "CHECK failed: real___cxa_throw != 0" (google/sanitizers#934).
      libstdcxx = run_command('bash', '-c', 'set -o pipefail; ldconfig -p | grep "libstdc++\.so\.6 " | awk \'NR==1{print $NF}\'', check : true).stdout().strip()
      if libstdcxx == ''
        error('libstdc++.so.6 not found via ldconfig -p; needed for LD_PRELOAD under b_sanitize=address')
      endif
      # detect_odr_violation=0: unsanitized CPython host trips false positives.
      python_bindings_env += ['LD_PRELOAD=' + libasan + ':' + libstdcxx, 'ASAN_OPTIONS=detect_leaks=0:detect_odr_violation=0']
    endif
    if sanitize.contains('undefined')
      python_bindings_env += ['UBSAN_OPTIONS=print_stacktrace=1:halt_on_error=1']
    endif

    # --capture=sys (not the default fd capture): sanitizer reports are written to
    # fd 2 from C and the process exits right after, so with fd capture pytest
    # swallows the report and the log shows only "exit status 1".
    # -o pythonpath: pyproject.toml puts builddir/python first, which in any other build
    # directory (clang, asan, tsan) would test builddir's extension instead of this one.
    test('python_bindings',
      python3,
      args : ['-m', 'pytest', meson.project_source_root() / 'python/tests/test_prism_python.py', meson.project_source_root() / 'python/tests/test_diagram.py', meson.project_source_root() / 'python/tests/test_terminal.py', meson.project_source_root() / 'python/tests/test_plot_graphs.py', meson.project_source_root() / 'python/tests/test_line_edits.py', meson.project_source_root() / 'python/tests/test_find.py', meson.project_source_root() / 'python/tests/test_log_view.py', meson.project_source_root() / 'python/tests/test_project_templates.py', '-q', '-ra', '--capture=sys', '--import-mode=importlib',
              '-o', 'pythonpath=' + meson.project_build_root() / 'python'],
      env : python_bindings_env,
      depends : _prism_ext,
      timeout : 120,
    )
  endif
endif
