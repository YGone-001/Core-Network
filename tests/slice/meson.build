test5gc_slice_sources = files('''
    abts-main.c
    same-dnn-test.c
    different-dnn-test.c
    paging-test.c
'''.split())

test5gc_slice_exe = executable('slice',
    sources : test5gc_slice_sources,
    c_args : testunit_core_cc_flags,
    dependencies : libtest5gc_dep)

test('slice',
    test5gc_slice_exe,
    is_parallel : false,
    suite: '5gc')
