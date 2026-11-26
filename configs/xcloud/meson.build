xcloud_sysconfdir = join_paths(sysconfdir, 'xcloud')
meson.add_install_script(python3_exe, '-c',
        mkdir_p.format(xcloud_sysconfdir))

xcloud_conf = '''
    mme.yaml
    sgwc.yaml
    sgwu.yaml
    smf.yaml
    amf.yaml
    upf.yaml
    hss.yaml
    pcrf.yaml
    nrf.yaml
    scp.yaml
    sepp1.yaml
    sepp2.yaml
    ausf.yaml
    udm.yaml
    udr.yaml
    pcf.yaml
    nssf.yaml
    bsf.yaml
    ocs.yaml
'''.split()

foreach file : xcloud_conf
    gen = configure_file(
            input : file + '.in',
            output : file,
            configuration : conf_data)
    meson.add_install_script(python3_exe, '-c',
            install_conf.format(gen, xcloud_sysconfdir))
endforeach

subdir('tls')
subdir('hnet')
