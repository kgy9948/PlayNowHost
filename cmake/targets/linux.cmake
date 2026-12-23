# linux specific target definitions

# The program must also run on distributions with an older C++ runtime than the compiler's.
# (packaging/linux/build.sh links the other libraries that differ between distributions statically as well.)
target_link_options(sunshine PRIVATE -static-libstdc++ -static-libgcc -Wl,--as-needed -Wl,-z,relro,-z,now)
