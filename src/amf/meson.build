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

libamf_sources = files('''
    metrics.h

    context.c
    event.c
    timer.c

    nausf-build.c
    nausf-handler.c

    nudm-build.c
    nudm-handler.c

    nsmf-build.c
    nsmf-handler.c

    npcf-build.c
    npcf-handler.c

    nnssf-build.c
    nnssf-handler.c

    nnrf-build.c
    nnrf-handler.c

    namf-build.c
    namf-handler.c
    namf-oam.c
    sbi-path.c

    ngap-sctp.c
    ngap-build.c
    ngap-handler.c
    ngap-path.c
    ngap-sm.c

    nas-security.c

    gmm-build.c
    gmm-handler.c
    nas-path.c
    gmm-sm.c

    amf-sm.c

    init.c
    metrics.c
    gnb-info.c
    ue-info.c
    ../../lib/metrics/prometheus/json_pager.c
'''.split())

libamf = static_library('amf',
    sources : libamf_sources,
    include_directories : lic_inc,
    c_args : lic_c_args,
    dependencies : [libmetrics_dep,
                    libsctp_dep,
                    libngap_dep,
                    libnas_5gs_dep,
                    lic_deps,
                    libsbi_dep],
    install : false)

libamf_dep = declare_dependency(
    link_with : libamf,
    dependencies : [libmetrics_dep,
                    libsctp_dep,
                    libngap_dep,
                    libnas_5gs_dep,
                    libsbi_dep])

amf_sources = files('''
    app.c
    ../main.c
'''.split())

executable('amfd',
    sources : amf_sources,
    c_args : ['-DDEFAULT_CONFIG_FILENAME="@0@/amf.yaml"'.format(xcloud_sysconfdir), '-DPRODUCT_NAME="xcloud-gnc-amf"'] + lic_c_args,
    include_directories : [srcinc, lic_inc],
    dependencies : libamf_dep,
    install_rpath : libdir,
    install : true)
