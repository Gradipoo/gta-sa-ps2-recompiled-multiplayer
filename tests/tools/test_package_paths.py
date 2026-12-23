"""tools/package_paths_check.py: a CMake file that needs a left-out path is found, a guarded one is not."""
import os
import sys
import unittest

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "..", "tools"))
import package_paths_check as check  # noqa: E402


class PackagePaths(unittest.TestCase):
    def test_left_out_path_is_found(self):
        text = 'add_executable(x "${CMAKE_SOURCE_DIR}/tests/x/check.cpp")'
        self.assertEqual(check.missing_paths("src/render/CMakeLists.txt", text), [(1, "tests/x/check.cpp")])

    def test_guard_and_comment(self):
        text = ('if(EXISTS "${CMAKE_SOURCE_DIR}/tests/x/check.cpp")  # and tests/y.cpp\n'
                '    add_executable(x "${CMAKE_SOURCE_DIR}/tests/x/check.cpp")\n')
        self.assertEqual(check.missing_paths("CMakeLists.txt", text), [])

    def test_message_text(self):
        self.assertEqual(check.missing_paths("CMakeLists.txt", 'message(FATAL_ERROR "tests/x is missing")'), [])

    def test_shipped_paths(self):
        text = 'add_executable(t tests/a.cpp)\nfile(GLOB r "${CMAKE_SOURCE_DIR}/examples/mods/multiplayer-race/scripts/*.lua")'
        self.assertEqual(check.missing_paths("third_party/lib/CMakeLists.txt", text), [])


if __name__ == "__main__":
    unittest.main()
