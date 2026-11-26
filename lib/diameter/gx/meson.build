libdiameter_gx_sources = files('''
    ogs-diameter-gx.h
    
    message.h

    dict.c
    message.c
'''.split())

libdiameter_gx_inc = include_directories('.')

libdiameter_gx = library('ogsdiameter-gx',
    sources : libdiameter_gx_sources,
    version : libogslib_version,
    c_args : libdiameter_common_cc_flags,
    include_directories : libdiameter_gx_inc,
    dependencies : libdiameter_common_dep,
    install : true)

libdiameter_gx_dep = declare_dependency(
    link_with : libdiameter_gx,
    include_directories : libdiameter_gx_inc,
    dependencies : libdiameter_common_dep)
