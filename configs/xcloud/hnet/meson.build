hnet_sysconfdir = join_paths(xcloud_sysconfdir, 'hnet')
meson.add_install_script(python3_exe, '-c',
        mkdir_p.format(hnet_sysconfdir))

hnet_security = '''
  curve25519-1.key
  secp256r1-2.key
  curve25519-3.key
  secp256r1-4.key
  curve25519-5.key
  secp256r1-6.key
'''.split()

foreach file : hnet_security
    gen = configure_file(
            input : file,
            output : file,
            configuration : conf_data)
    meson.add_install_script(python3_exe, '-c',
            install_conf.format(gen, hnet_sysconfdir))
endforeach
