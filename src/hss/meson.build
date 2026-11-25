# Copyright (C) 2019-2023 by Sukchan Lee <acetcom@gmail.com>

# This file is part of Open5GS.

# This program is free software: you can redistribute it and/or modify
# it under the terms of the GNU Affero General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# This program is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
# GNU General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with this program.  If not, see <https://www.gnu.org/licenses/>.
if get_option('lic')
  cc = meson.get_compiler('c')
  liblic_access_dep = cc.find_library('lic_access', dirs:['/usr/xdev/lib'])
  libmdtp_dep = cc.find_library('mdtp', dirs:['/usr/xdev/lib'])
  libnetLib_net_dep = cc.find_library('netLib_net_cpp11', dirs:['/usr/xdev/lib'])
  libnetLib_base_dep = cc.find_library('netLib_base_cpp11', dirs:['/usr/xdev/lib'])
  libBaseLib_dep = cc.find_library('BaseLib', dirs:['/usr/xdev/lib'])
  libstdcpp_dep = cc.find_library('stdc++')
  lic_inc = include_directories('/usr/xdev/include')
  lic_deps = [liblic_access_dep, libmdtp_dep, libBaseLib_dep, libnetLib_net_dep, libnetLib_base_dep, libstdcpp_dep]
  lic_c_args = ['-DENABLE_LIC']
else
  lic_inc = []
  lic_deps = []
  lic_c_args = []
endif

libhss_sources = files('''
    hss-context.h
    hss-fd-path.h
    hss-s6a-path.h
    hss-event.h
    hss-timer.h
    hss-sm.h
    metrics.h

    hss-init.c
    hss-context.c
    hss-event.c
    hss-timer.c
    hss-sm.c

    hss-s6a-path.c
    hss-cx-path.c
    hss-swx-path.c

    hss-fd-path.c

    metrics.c
'''.split())

libhss = static_library('hss',
    sources : libhss_sources,
    include_directories : lic_inc,
    c_args : lic_c_args,
    dependencies : [libmetrics_dep,
                    libapp_dep,
                    libcrypt_dep,
                    libdbi_dep,
                    libdiameter_s6a_dep,
                    libdiameter_cx_dep,
                    lic_deps,
                    libdiameter_swx_dep],
    install : false)

libhss_dep = declare_dependency(
    link_with : libhss,
    dependencies : [libmetrics_dep,
                    libapp_dep,
                    libcrypt_dep,
                    libdbi_dep,
                    libdiameter_s6a_dep,
                    libdiameter_cx_dep,
                    libdiameter_swx_dep])

hss_sources = files('''
    app-init.c
    ../main.c
'''.split())

executable('hssd',
    sources : hss_sources,
    c_args : ['-DDEFAULT_CONFIG_FILENAME="@0@/hss.yaml"'.format(open5gs_sysconfdir), '-DPRODUCT_NAME="xcloud-gdm-hss"'] + lic_c_args,
    include_directories : [srcinc, lic_inc],
    dependencies : libhss_dep,
    install_rpath : libdir,
    install : true)
