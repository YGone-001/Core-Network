libtestcommon_conf = configuration_data()
libtestcommon_conf.set_quoted('MESON_BUILD_ROOT', xcloud_build_dir)
configure_file(output : 'test-config-private.h',
               configuration : libtestcommon_conf)

libtestcommon_sources = files('''
    sctp.c
    gtpu.c
    context.c
    application.c

    ngap-build.c
    ngap-handler.c
    ngap-path.c

    gmm-build.c
    gmm-handler.c
    gsm-build.c
    gsm-handler.c

    s1ap-build.c
    s1ap-handler.c
    s1ap-path.c

    emm-build.c
    emm-handler.c
    esm-build.c
    esm-handler.c

    nas-path.c
    nas-encoder.c
    nas-security.c

    sgsap-build.c
'''.split())

libtestcommon_inc = include_directories('.')

libtestcommon = static_library('testcomon',
    sources : libtestcommon_sources,
    c_args : testunit_core_cc_flags,
    include_directories : [libtestcommon_inc, testinc, srcinc],
    dependencies : [libcore_dep,
                    libipfw_dep,
                    libapp_dep,
                    libdbi_dep,
                    libsctp_dep,
                    libgtp_dep,
                    libs1ap_dep,
                    libngap_dep,
                    libnas_eps_dep,
                    libnas_5gs_dep,
                    libdiameter_rx_dep,
                    libdiameter_cx_dep,
                    libdiameter_swx_dep,
                    libdiameter_s6b_dep,
                    libaf_dep],
    install : false)

libtestcommon_dep = declare_dependency(
    link_with : libtestcommon,
    include_directories : [libtestcommon_inc, testinc, srcinc],
    dependencies : [libcore_dep,
                    libipfw_dep,
                    libapp_dep,
                    libdbi_dep,
                    libsctp_dep,
                    libgtp_dep,
                    libs1ap_dep,
                    libngap_dep,
                    libnas_eps_dep,
                    libnas_5gs_dep,
                    libdiameter_rx_dep,
                    libdiameter_cx_dep,
                    libdiameter_swx_dep,
                    libdiameter_s6b_dep,
                    libaf_dep])
