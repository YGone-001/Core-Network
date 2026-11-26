pfcp_conf = configuration_data()

pfcp_headers = ('''
    netinet/ip.h
    netinet/ip6.h
    netinet/udp.h
    netinet/tcp.h
'''.split())

foreach h : pfcp_headers
    if cc.has_header(h)
        define = 'HAVE_' + h.underscorify().to_upper()
        pfcp_conf.set(define, 1)
    endif
endforeach

configure_file(output : 'pfcp-config.h', configuration : pfcp_conf)

libpfcp_sources = files('''
    ogs-pfcp.h

    message.h
    types.h
    conv.h
    build.h
    handler.h
    path.h
    xact.h
    context.h
    rule-match.h
    util.h

    message.c
    types.c
    conv.c
    build.c
    handler.c
    path.c
    xact.c
    context.c
    rule-match.c
    util.c
'''.split())

libpfcp_inc = include_directories('.')

libpfcp = library('ogspfcp',
    sources : libpfcp_sources,
    version : libogslib_version,
    c_args : '-DOGS_PFCP_COMPILATION',
    include_directories : [libpfcp_inc, libinc],
    dependencies : libgtp_dep,
    install_rpath : libdir,
    install : true)

libpfcp_dep = declare_dependency(
    link_with : libpfcp,
    include_directories : [libpfcp_inc, libinc],
    dependencies : libgtp_dep)
