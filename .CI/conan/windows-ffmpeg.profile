[buildenv]
# FFmpeg configures from its build directory. Conan's basic_layout puts the
# generated .pc files under conan/. Keep the path relative for native pkgconf
# so MSYS2 does not have to translate a Windows drive letter or path list.
ffmpeg/7.1.5:PKG_CONFIG_LIBDIR=conan
