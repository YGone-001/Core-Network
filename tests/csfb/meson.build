testapp_csfb_sources = files('''
    abts-main.c
    mo-idle-test.c
    mt-idle-test.c
    mo-active-test.c
    mt-active-test.c
    mo-sms-test.c
    mt-sms-test.c
    tau-test.c
    crash-test.c
'''.split())

testapp_csfb_exe = executable('csfb',
    sources : testapp_csfb_sources,
    c_args : testunit_core_cc_flags,
    dependencies : libtestepc_dep)

test('csfb', testapp_csfb_exe, is_parallel : false, suite: 'epc')
