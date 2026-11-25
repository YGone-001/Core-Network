# Copyright (C) 2019-2022 by Sukchan Lee <acetcom@gmail.com>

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

libudm_sources = files('''
    context.c
    event.c

    nnrf-handler.c
    nudm-handler.c

    nudr-build.c
    nudr-handler.c
    ue-sm.c
    sess-sm.c

    sbi-path.c
    udm-sm.c

    init.c
'''.split())

libudm = static_library('udm',
    sources : libudm_sources,
    include_directories : lic_inc,
    c_args : lic_c_args,
    dependencies : [lic_deps,
                    libsbi_dep],
    install : false)

libudm_dep = declare_dependency(
    link_with : libudm,
    dependencies : [lic_deps,
                    libsbi_dep])

udm_sources = files('''
    app.c
    ../main.c
'''.split())

executable('udmd',
    sources : udm_sources,
    c_args : ['-DDEFAULT_CONFIG_FILENAME="@0@/udm.yaml"'.format(open5gs_sysconfdir), '-DPRODUCT_NAME="xcloud-gdm-udm"'] + lic_c_args,
    include_directories : [srcinc, lic_inc],
    dependencies : libudm_dep,
    install_rpath : libdir,
    install : true)
