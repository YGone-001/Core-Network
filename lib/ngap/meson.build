libngap_sources = files('''
    conv.c
    message.c
    build.c
'''.split())

libngap_inc = include_directories('.')

libngap = library('ogsngap',
    sources : libngap_sources,
    version : libogslib_version,
    c_args : '-DOGS_NGAP_COMPILATION',
    include_directories : [libngap_inc, libinc],
    dependencies : libasn1c_ngap_dep,
    install_rpath : libdir,
    install : true)

libngap_dep = declare_dependency(
    link_with : libngap,
    include_directories : [libngap_inc, libinc],
    dependencies : libasn1c_ngap_dep)
