testunit_core_sources = files('''
    list-test.c
    pool-test.c
    strings-test.c
    time-test.c
    conv-test.c
    log-test.c
    pkbuf-test.c
    memory-test.c
    rbtree-test.c
    timer-test.c
    thread-test.c
    socket-test.c
    queue-test.c
    poll-test.c
    tlv-test.c
    fsm-test.c
    hash-test.c
    uuid-test.c
    abts-main.c
'''.split())

testunit_core_cc_flags = []
if cc.get_id() == 'gcc' or cc.get_id() == 'clang'
    testunit_core_cc_flags += cc.get_supported_arguments([
                    '-Wno-missing-prototypes',
                    '-Wno-missing-declarations',
                    '-Wno-discarded-qualifiers',
                    '-Wno-incompatible-pointer-types',
                    '-Wno-unused-variable',
                    '-Wno-deprecated-declarations'])
endif

testunit_core_exe = executable('core',
    sources : testunit_core_sources,
    c_args : testunit_core_cc_flags,
    dependencies : libcore_dep)

test('core', testunit_core_exe, is_parallel : false, suite: 'unit')
