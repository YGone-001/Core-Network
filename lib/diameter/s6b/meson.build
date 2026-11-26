libdiameter_s6b_sources = files('''
    ogs-diameter-s6b.h
    message.h

    message.c
'''.split())

libdiameter_s6b_inc = include_directories('.')

libdiameter_s6b = library('ogsdiameter-s6b',
    sources : libdiameter_s6b_sources,
    version : libogslib_version,
    c_args : libdiameter_common_cc_flags,
    include_directories : libdiameter_s6b_inc,
    dependencies : libdiameter_rx_dep,
    install : true)

libdiameter_s6b_dep = declare_dependency(
    link_with : libdiameter_s6b,
    include_directories : libdiameter_s6b_inc,
    dependencies : libdiameter_rx_dep)
