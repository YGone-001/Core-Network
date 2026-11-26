libdiameter_rx_sources = files('''
    ogs-diameter-rx.h
    
    message.h

    dict.c
    message.c
'''.split())

libdiameter_rx_inc = include_directories('.')

libdiameter_rx = library('ogsdiameter-rx',
    sources : libdiameter_rx_sources,
    version : libogslib_version,
    c_args : libdiameter_common_cc_flags,
    include_directories : libdiameter_rx_inc,
    dependencies : libdiameter_common_dep,
    install : true)

libdiameter_rx_dep = declare_dependency(
    link_with : libdiameter_rx,
    include_directories : libdiameter_rx_inc,
    dependencies : libdiameter_common_dep)
