libaf_sources = files('''
    context.c
    event.c
    local.c

    nnrf-handler.c

    nbsf-build.c
    nbsf-handler.c

    npcf-build.c
    npcf-handler.c

    sbi-path.c
    af-sm.c

    init.c
'''.split())

libaf = static_library('af',
    sources : libaf_sources,
    dependencies : [libapp_dep,
                    libcrypt_dep,
                    libsbi_dep],
    install : false)

libaf_dep = declare_dependency(
    link_with : libaf,
    dependencies : [libapp_dep,
                    libcrypt_dep,
                    libsbi_dep])
