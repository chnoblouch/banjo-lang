import os
import subprocess
import platform
import shutil
from pathlib import Path

import framework
from framework import Test, ProcessResult, TestResult, run_process, run_tests, find_executable


SKIPPED_TESTS = set([
    "edge_cases.operators_on_literals.0",
    "edge_cases.operators_on_literals.1",
    "errors.expected_integer.1",
    "errors.expected_integer.2",
    "errors.expr_category.decl.3",
    "errors.expr_category.decl.7",
    "errors.expr_category.stmt.2",
    "errors.pointer_to_local_escapes.0",
    "errors.pointer_to_local_escapes.1",
    "errors.pointer_to_local_escapes.2",
    "errors.pointer_to_local_escapes.3",
    "errors.expr_category.value.2",
    "errors.expected_integer.0",
    "errors.expected_bool.0",
    "errors.expected_bool.1",
    "errors.cannot_negate.0",
    "errors.cannot_negate.1",
    "errors.cannot_iter.4",
    "errors.recursive_struct.6",
    "errors.generic_arg_inference_conflict.0",
    "errors.generic_arg_inference_conflict.1",
    "errors.not_a_method.0",
    "errors.not_a_method.1",
    "errors.not_a_method.2",
    "errors.not_a_method.3",
    "features.meta_if.8",
    "features.meta_for.0",
    "features.generics.protos.3",
    "features.deinit.use_in_expr.8",
    "features.proto.generic_to_ptr.2",
    "fixed_bugs.generics.field_array_of_self.0",
    "fixed_bugs.generics.field_array_of_self.1",
    "fixed_bugs.meta_if_dependencies_not_analyzed_yet",
    "fixed_bugs.generics_if_not_resource",
    "fixed_bugs.block_in_meta",
    "fixed_bugs.field_func_ptr_call",
])

SKIPPED_TESTS_WASM = set([
    "features.meta_expr.size.0",
    "features.meta_expr.size.1",
    "features.meta_expr.size.2",
    "features.meta_expr.size.3",
    "features.generics.constraint.builtin.13",
    "features.generics.operators.17",
    "stdlib.stack_trace.0",
    "stdlib.stack_trace.1",
    "stdlib.stack_trace.2",
    "stdlib.stack_trace.3",
    "stdlib.net.tcp.0",
    "stdlib.net.tcp.1",
    "stdlib.net.tcp.2",
    "stdlib.net.tcp.3",
])

SKIPPED_TESTS_OPTIMIZED = set([
    "stdlib.stack_trace.0",
    "stdlib.stack_trace.1",
    "stdlib.stack_trace.2",
    "stdlib.stack_trace.3",
])


is_windows = platform.system() == "Windows"
is_linux = platform.system() == "Linux"
is_macos = platform.system() == "Darwin"


def run_test(test, conditions):
    uses_fs = False

    for condition, args in conditions:
        if condition in ("write_file", "create_dir"):
            uses_fs = True
            break

    if uses_fs:
        working_dir = Path("_tmp").absolute()
        working_dir.mkdir()
        os.chdir(working_dir)

    for condition, args in conditions:
        if condition == "write_file":
            path = Path(args[0])
            content = args[1]

            with open(path, "wb") as f:
                f.write(content.encode("utf-8"))
        elif condition == "create_dir":
            path = Path(args[0])
            path.mkdir()

    for condition, _ in conditions:
        if condition == "output":
            result = check_output(test, conditions)
            break
        elif condition == "exitcode":
            result = check_exit_code(test, conditions)
            break
        elif condition == "compiles":
            result = check_compiles(test, conditions)
            break
        elif condition == "no_reports":
            result = check_no_reports(test, conditions)
            break
        elif condition == "file":
            result = check_file(test, conditions)
            break
        elif condition in ("error", "warning"):
            result = check_reports(test, conditions)
            break

    if uses_fs:
        os.chdir(os.pardir)
        shutil.rmtree(working_dir)

    return result


def check_output(test, conditions):
    for condition, args in conditions:
        if condition == "output":
            expected_output = args[0]
            break

    result = run_executable(test)

    if result.exit_code != 0:
        return TestResult(False, "unexpected exit code", 0, result.exit_code)
    elif result.stdout == expected_output:
        return TestResult(True)
    else:
        return TestResult(False, "unexpected output", expected_output, result.stdout)


def check_exit_code(test, conditions):
    for condition, args in conditions:
        if condition == "exitcode":
            expected_exit_code = int(args[0])
            break

    result = run_executable(test)

    if result.exit_code == expected_exit_code:
        return TestResult(True)
    else:
        return TestResult(False, "unexpected exit code", expected_exit_code, result.exit_code)


def check_compiles(test, conditions):
    result = compile_source(test)

    if result.exit_code == 0:
        return TestResult(True)
    else:
        return TestResult(False, "unexpected exit code", 0, result.exit_code)


def check_no_reports(test, conditions):
    result = compile_source(test)

    if result.exit_code == 0:
        if len(result.stderr) == 0:
            return TestResult(True)
        else:
            return TestResult(False, "compiler returned with reports", None, None)
    else:
        return TestResult(False, "unexpected exit code", 0, result.exit_code)


def check_file(test, conditions):
    for condition, args in conditions:
        if condition == "file":
            path = Path(args[0])
            expected_content = args[1]
            break

    run_executable(test)

    if not path.exists():
        return TestResult(False, "file does not exist")

    with open(path, "rb") as f:
        content = f.read().decode("utf-8")

    path.unlink()

    if content == expected_content:
        return TestResult(True)
    else:
        return TestResult(False, "unexpected file content", expected_content, content)


def check_reports(test, conditions):
    result = compile_source(test)
    stderr_lines = result.stderr.splitlines()

    expected_reports = []

    for condition, args in conditions:
        if condition == "error":
            expected_reports.append(("error", args[1], args[0]))
        elif condition == "warning":
            expected_reports.append(("warning", args[1], args[0]))
        elif condition == "note":
            expected_reports.append(("note", args[1], args[0]))

    reports = []

    def add_report(type, line):
        message = line[len(type) + 2:]
        location = ":".join(stderr_lines[i + 1][3:].split(":")[-2:])
        reports.append((type, message, location))

    for i, line in enumerate(stderr_lines):
        if line.startswith("error: "):
            add_report("error", line)
        if line.startswith("warning: "):
            add_report("warning", line)
        elif line.startswith("note: "):
            add_report("note", line)

    if len(reports) != len(expected_reports):
        return TestResult(False, "unexpected number of reports", len(expected_reports), len(reports))

    for i in range(0, len(reports)):
        type, message, location = reports[i]
        expected_type, expected_message, expected_location = expected_reports[i]

        if type != expected_type:
            return TestResult(False, "unexpected report type", expected_type, type)
        elif message != expected_message:
            return TestResult(False, "unexpected report message", f"\"{expected_message}\"", f"\"{message}\"")
        elif location != expected_location:
            return TestResult(False, "unexpected report location", expected_location, location)

    return TestResult(True)


def compile_source(test):
    with open("tmp.bnj", "wb") as f:
        f.write(test.source.encode("utf-8"))

    compiler_path = find_executable("banjo-compiler")

    machine = platform.machine().lower()
    if machine in ("x86_64", "amd64"):
        arch = "x86_64"
    elif machine in ("aarch64", "arm64"):
        arch = "aarch64"

    if framework.test_wine:
        result = run_process([
            compiler_path,
            "--type", "executable",
            "--arch", arch,
            "--os", "windows",
            "--env", "gnu",
            "--opt-level", str(framework.opt_level),
            "--path", ".",
            "--no-color",
        ])
    elif framework.test_wasm:
        result = run_process([
            compiler_path,
            "--type", "executable",
            "--arch", "wasm",
            "--os", "emscripten",
            "--opt-level", str(framework.opt_level),
            "--path", ".",
            "--no-color",
        ])
    elif is_windows:
        result = run_process([
            compiler_path,
            "--type", "executable",
            "--arch", arch,
            "--os", "windows",
            "--env", "msvc",
            "--opt-level", str(framework.opt_level),
            "--path", ".",
            "--no-color",
        ])
    elif is_linux:
        result = run_process([
            compiler_path,
            "--type", "executable",
            "--arch", arch,
            "--os", "linux",
            "--env", "gnu",
            "--opt-level", str(framework.opt_level),
            "--path", ".",
            "--no-color",
        ])
    elif is_macos:
        result = run_process([
            compiler_path,
            "--type", "executable",
            "--arch", arch,
            "--os", "macos",
            "--opt-level", str(framework.opt_level),
            "--path", ".",
            "--no-color",
        ])

    try:
        os.remove("tmp.bnj")
    except OSError:
        pass

    return result


def run_executable(test):
    compile_source(test)

    if framework.test_wine:
        if not os.path.exists("output.o"):
            return ProcessResult("", "", 1)

        subprocess.run(["x86_64-w64-mingw32-gcc", "-otest.exe", "output.o", "-lws2_32"])

        try:
            os.remove("output.o")
        except OSError:
            pass

        if not os.path.exists("test.exe"):
            return ProcessResult("", "", 1)

        try:
            result = run_process(["wine", "./test.exe"], 10)
        except subprocess.TimeoutExpired:
            result = ProcessResult("", "<<timeout>>", 1)

        try:
            os.remove("test.exe")
        except OSError:
            pass
    elif framework.test_wasm:
        if not os.path.exists("output.o"):
            return ProcessResult("", "", 1)

        subprocess.run([
            "emcc",
            "-otest.js",
            "output.o",
            "-lnodefs.js",
            "-lnoderawfs.js",
            "-sEXIT_RUNTIME",
            "-sALLOW_MEMORY_GROWTH=1",
            "-sASSERTIONS",
            "-g",
            "-sSTACK_SIZE=4MB",
        ])

        try:
            os.remove("output.o")
        except OSError:
            pass

        if not os.path.exists("test.js"):
            return ProcessResult("", "", 1)

        result = run_process(["node", "./test.js"], 5)

        try:
            os.remove("test.js")
        except OSError:
            pass
    elif is_windows:
        if not os.path.exists("output.obj"):
            return ProcessResult("", "", 1)

        subprocess.run([
            "lld-link.exe",
            "output.obj",
            "msvcrt.lib",
            "kernel32.lib",
            "user32.lib",
            "legacy_stdio_definitions.lib",
            "ws2_32.lib",
            "/SUBSYSTEM:CONSOLE",
            "/STACK:4194304,4194304",
            "/OUT:test.exe",
        ])

        try:
            os.remove("output.obj")
        except OSError:
            pass

        if not os.path.exists("test.exe"):
            return ProcessResult("", "", 1)

        result = run_process(["./test.exe"], 5)

        try:
            os.remove("test.exe")
        except OSError:
            pass
    elif is_linux or is_macos:
        if not os.path.exists("output.o"):
            return ProcessResult("", "", 1)

        if is_linux:
            subprocess.run(["clang", "-fuse-ld=lld", "-lm", "-Wl,-no-pie", "-otest", "output.o"])
        else:
            subprocess.run(["clang", "-otest", "output.o"])

        try:
            os.remove("output.o")
        except OSError:
            pass

        if not os.path.exists("test"):
            return ProcessResult("", "", 1)

        try:
            result = run_process(["./test"], 5)
        except subprocess.TimeoutExpired:
            result = ProcessResult("", "<<timeout>>", 1)

        try:
            os.remove("test")
        except OSError:
            pass

    return result


def filter_test(test: Test):
    if test.name in SKIPPED_TESTS:
        return False

    if framework.test_wasm and test.name in SKIPPED_TESTS_WASM:
        return False
    
    if framework.opt_level != 0 and test.name in SKIPPED_TESTS_OPTIMIZED:
        return False

    return True


if __name__ == "__main__":
    run_tests(
        directory="compilation",
        file_name_extension=".bnj",
        runner=run_test,
        filter_fn=filter_test,
    )
