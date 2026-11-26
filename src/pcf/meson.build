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

libpcf_sources = files('''
    context.c
    metrics.c
    event.c

    nnrf-handler.c
    npcf-handler.c

    nudr-build.c
    nudr-handler.c

    nbsf-build.c
    nbsf-handler.c

    namf-build.c
    nsmf-build.c
    naf-build.c

    am-sm.c
    sm-sm.c

    sbi-path.c
    pcf-sm.c

    pcf-fd-path.c

    init.c
'''.split())

libpcf = static_library('pcf',
    sources : libpcf_sources,
    include_directories : lic_inc,
    c_args : lic_c_args,
    dependencies : [libdbi_dep,
                    libmetrics_dep,
                    libsbi_dep,
                    lic_deps,
                    libdiameter_rx_dep],
    install : false)

libpcf_dep = declare_dependency(
    link_with : libpcf,
    dependencies : [libdbi_dep,
                    libmetrics_dep,
                    libsbi_dep,
                    lic_deps,
                    libdiameter_rx_dep])

pcf_sources = files('''
    app.c
    ../main.c
'''.split())

executable('pcfd',
    sources : pcf_sources,
    c_args : ['-DDEFAULT_CONFIG_FILENAME="@0@/pcf.yaml"'.format(xcloud_sysconfdir), '-DPRODUCT_NAME="xcloud-gpc-pcf"'] + lic_c_args,
    include_directories : [srcinc, lic_inc],
    dependencies : libpcf_dep,
    install_rpath : libdir,
    install : true)
