libtun_sources = files('''
    ogs-tun.h

    tunio.c
'''.split())

if host_system == 'linux'
    libtun_sources += files('linux-setup.c')
elif host_system == 'windows'
    libtun_sources += files('windows-setup.c')
else
    libtun_sources += files('mac-setup.c')
endif

libtun_inc = include_directories('.')

libtun = library('ogstun',
    sources : libtun_sources,
    version : libogslib_version,
    c_args : '-DOGS_TUN_COMPILATION',
    include_directories : [libtun_inc, libinc],
    dependencies : libipfw_dep,
    install : true)

libtun_dep = declare_dependency(
    link_with : libtun,
    include_directories : [libtun_inc, libinc],
    dependencies : libipfw_dep)
