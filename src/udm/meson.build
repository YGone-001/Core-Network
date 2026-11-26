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
    c_args : ['-DDEFAULT_CONFIG_FILENAME="@0@/udm.yaml"'.format(xcloud_sysconfdir), '-DPRODUCT_NAME="xcloud-gdm-udm"'] + lic_c_args,
    include_directories : [srcinc, lic_inc],
    dependencies : libudm_dep,
    install_rpath : libdir,
    install : true)
