libsctp_conf = configuration_data()

libsctp_headers = ('''
    netinet/sctp.h
'''.split())

foreach h : libsctp_headers
    if cc.has_header(h)
        define = 'HAVE_' + h.underscorify().to_upper()
        libsctp_conf.set(define, 1)
    endif
endforeach

libsctp_sources = files('''
    ogs-sctp.h

    ogs-sctp.c
'''.split())

if host_system == 'darwin'
    sctp_dep = dependency('usrsctp',
        version: ['>=0.9.5'],
        fallback: ['usrsctp', 'usrsctp_dep'],
        default_options: [
            'sctp_build_programs=false',
#            'sctp_debug=@0@'.format(true),
        ])

    libsctp_sources += files('ogs-usrsctp.c')
    libsctp_conf.set('HAVE_USRSCTP', 1)
else
    sctp_dep = cc.find_library('sctp', required : false)
    libsctp_sources += files('ogs-lksctp.c')
endif

configure_file(output : 'sctp-config.h', configuration : libsctp_conf)

libsctp_inc = include_directories('.')

libsctp = library('ogssctp',
    sources : libsctp_sources,
    version : libogslib_version,
    c_args : '-DOGS_SCTP_COMPILATION',
    include_directories : [libsctp_inc, libinc],
    dependencies : [libapp_dep, sctp_dep],
    install : true)

libsctp_dep = declare_dependency(
    link_with : libsctp,
    include_directories : [libsctp_inc, libinc],
    dependencies : [libapp_dep, sctp_dep])
