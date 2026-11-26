libdiameter_s6a_sources = files('''
    ogs-diameter-s6a.h

    message.h

    dict.c
    message.c
'''.split())

libdiameter_s6a_inc = include_directories('.')

libdiameter_s6a = library('ogsdiameter-s6a',
    sources : libdiameter_s6a_sources,
    version : libogslib_version,
    c_args : libdiameter_common_cc_flags,
    include_directories : [libdiameter_s6a_inc, libcrypt_inc],
    dependencies : libdiameter_common_dep,
    install : true)

libdiameter_s6a_dep = declare_dependency(
    link_with : libdiameter_s6a,
    include_directories : [libdiameter_s6a_inc, libcrypt_inc],
    dependencies : libdiameter_common_dep)
