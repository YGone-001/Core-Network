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

libsgwc_sources = files('''
    event.h
    timer.h
    context.h 
    gtp-path.h
    s11-build.h
    s11-handler.h
    s5c-handler.h 
    sxa-build.h
    sxa-handler.h
    pfcp-path.h
    sgwc-sm.h

    init.c
    event.c
    timer.c
    context.c 
    gtp-path.c
    s11-build.c
    s11-handler.c
    s5c-handler.c 
    sxa-build.c
    sxa-handler.c
    pfcp-path.c
    pfcp-sm.c
    sgwc-sm.c
'''.split())

libsgwc = static_library('sgwc',
    sources : libsgwc_sources,
    include_directories : lic_inc,
    c_args : lic_c_args,
    dependencies : [libpfcp_dep,
                    lic_deps],
    install : false)

libsgwc_dep = declare_dependency(
    link_with : libsgwc,
    dependencies : [libpfcp_dep,
                    lic_deps])

sgwc_sources = files('''
    app.c
    ../main.c
'''.split())

executable('sgwcd',
    sources : sgwc_sources,
    c_args : ['-DDEFAULT_CONFIG_FILENAME="@0@/sgwc.yaml"'.format(xcloud_sysconfdir), '-DPRODUCT_NAME="xcloud-gnc-sgwc"'] + lic_c_args,
    include_directories : [srcinc, lic_inc],
    dependencies : libsgwc_dep,
    install_rpath : libdir,
    install : true)
