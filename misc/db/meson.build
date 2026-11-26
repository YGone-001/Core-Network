misc_db = '''
    xcloud-dbctl
'''.split()

foreach file : misc_db
    configure_file(
            input : file,
            output : file,
            configuration : conf_data)
endforeach
