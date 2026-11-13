#! /bin/bash

#meson setup build-lic -Dlic=true

meson setup build --prefix=`pwd`/install
#meson setup --wipe build --prefix=`pwd`/install
ninja -C build

cd build
ninja install
