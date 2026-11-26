libs1ap_sources = files('''
    ogs-s1ap.h

    conv.h
    message.h 
    build.h

    conv.c 
    message.c
    build.c
'''.split())

libs1ap_inc = include_directories('.')

libs1ap = library('ogss1ap',
    sources : libs1ap_sources,
    version : libogslib_version,
    c_args : '-DOGS_S1AP_COMPILATION',
    include_directories : [libs1ap_inc, libinc],
    dependencies : libasn1c_s1ap_dep,
    install : true)

libs1ap_dep = declare_dependency(
    link_with : libs1ap,
    include_directories : [libs1ap_inc, libinc],
    dependencies : libasn1c_s1ap_dep)
