testunit_unit_sources = files('''
    abts-main.c
    proto-message-test.c
    s1ap-message-test.c
    nas-message-test.c
    gtp-message-test.c
    ngap-message-test.c
    sbi-message-test.c
    security-test.c
    nrf-discovery-test.c
    crash-test.c
'''.split())

testunit_unit_exe = executable('unit',
    sources : testunit_unit_sources,
    c_args : [testunit_core_cc_flags, sbi_cc_flags],
    dependencies : [libs1ap_dep,
                    libgtp_dep,
                    libngap_dep,
                    libnas_eps_dep,
                    libsbi_dep])

test('unit', testunit_unit_exe, is_parallel : false, suite: 'unit')

nchf_response_test_exe = executable('nchf-response-test',
    sources : files('../../src/smf/nchf-response.c', 'nchf-response-test.c'),
    c_args : [testunit_core_cc_flags, sbi_cc_flags],
    include_directories : include_directories('../../src/smf'),
    dependencies : [libsbi_dep])

test('nchf-response', nchf_response_test_exe, is_parallel : false, suite: 'unit')
