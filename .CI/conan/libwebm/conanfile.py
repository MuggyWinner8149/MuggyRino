# SPDX-License-Identifier: MIT

from os import path

from conan import ConanFile
from conan.tools.cmake import CMake, CMakeToolchain, cmake_layout
from conan.tools.files import copy, get, patch


class MuggyRinoLibwebm(ConanFile):
    """Build the pinned libwebm parser with an MSVC access-check fix."""

    name = "libwebm"
    version = "1.0.0.32"
    license = "BSD-3-Clause"
    homepage = "https://chromium.googlesource.com/webm/libwebm/"
    settings = "os", "arch", "compiler", "build_type"
    options = {
        "shared": [True, False],
        "with_pes_ts": [True, False],
        "with_new_parser_api": [True, False],
    }
    default_options = {
        "shared": False,
        "with_pes_ts": True,
        "with_new_parser_api": False,
    }
    exports_sources = "msvc-parser-access.patch"

    def layout(self):
        cmake_layout(self, src_folder="src")

    def source(self):
        get(
            self,
            url=f"https://github.com/webmproject/libwebm/archive/refs/tags/libwebm-{self.version}.tar.gz",
            sha256="7fd5e085bda9f8031cf2ad2a1e52d9b7b29cba9c0b96ad2ce794ce89e4249eb8",
            strip_root=True,
        )
        patch(self, patch_file="msvc-parser-access.patch", strip=1)

    def generate(self):
        toolchain = CMakeToolchain(self)
        toolchain.variables.update(
            ENABLE_WEBMTS=self.options.with_pes_ts,
            ENABLE_WEBM_PARSER=self.options.with_new_parser_api,
            ENABLE_WEBMINFO=False,
            ENABLE_SAMPLE_PROGRAMS=False,
        )
        toolchain.generate()

    def build(self):
        cmake = CMake(self)
        cmake.configure()
        cmake.build()

    def package(self):
        CMake(self).install()
        copy(self, "LICENSE.TXT", self.source_folder, path.join(self.package_folder, "licenses"))

    def package_info(self):
        self.cpp_info.set_property("cmake_file_name", "webm")
        self.cpp_info.set_property("cmake_target_name", "webm::webm")
        self.cpp_info.libs = ["webm"]
        self.cpp_info.includedirs.append("include/webm")
