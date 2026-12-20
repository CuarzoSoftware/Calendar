project(
    'cz-calendar',
    'c', 'cpp',
    version : '0.1.0',
    meson_version: '>= 0.60.0',
    default_options: [
        'warning_level=2',
        'cpp_std=c++20',
    ]
)

# Installed, or built with it in the Cuarzo tree (subprojects/cz-calendar)
cz_core_dep     = dependency('cz-core', fallback : ['cz-core', 'cz_core_dep'])
cz_taskd_dep    = dependency('cz-taskd', fallback : ['cz-taskd', 'cz_taskd_dep'])
cz_services_dep = dependency('cz-services', fallback : ['cz-services', 'cz_services_dep'])

# -------------- MODEL --------------

# The calendars and events: shared by the app and its task (so built position independent)
model = static_library(
    'cz-calendar-model',
    sources : run_command('find', './src/Model', '-type', 'f', '-name', '*.cpp', check : false).stdout().strip().split('\n'),
    include_directories : ['./src'],
    dependencies : [cz_core_dep],
    pic : true,
    install : false)

model_dep = declare_dependency(
    include_directories : ['./src'],
    dependencies : [cz_core_dep],
    link_with : model)

# -------------- TASK --------------

# The alerts and the Internet accounts' calendars, even while the app isn't running: loaded by cz-taskd from its tasks directory
tasks_dir = cz_taskd_dep.get_variable(pkgconfig : 'tasksdir', internal : 'tasksdir')
cpp = meson.get_compiler('cpp')

shared_module(
    'cz-calendar-alerts',
    sources : ['src/Task/AlertsTask.cpp', 'src/Task/Syncer.cpp'],
    include_directories : ['./src'],
    cpp_args : cpp.get_supported_arguments('-fno-gnu-unique'), # So cz-taskd can unload it (and load it again updated)
    dependencies : [model_dep, cz_core_dep, cz_taskd_dep, cz_services_dep],
    name_prefix : '',
    install : true,
    install_dir : tasks_dir)

# -------------- APP --------------

if get_option('app')
    cz_skia_dep   = dependency('cz-skia', fallback : ['cz-skia', 'cz_skia_dep'], include_type : 'system')
    cz_ream_dep   = dependency('cz-ream', fallback : ['cz-ream', 'cz_ream_dep'])
    cz_kay_dep    = dependency('cz-kay', fallback : ['cz-kay', 'cz_kay_dep'])
    cz_marco_dep  = dependency('cz-marco', fallback : ['cz-marco', 'cz_marco_dep'])
    cz_heaven_dep = dependency('cz-heaven-client', fallback : ['cz-heaven', 'cz_heaven_client_dep'])
    systemd_dep   = dependency(['libsystemd', 'libelogind', 'basu'])

    executable(
        'cz-calendar',
        sources : run_command('find', './src/App', '-type', 'f', '-name', '*.cpp', check : false).stdout().strip().split('\n'),
        include_directories : ['./src'],
        cpp_args : ['-DAPP_VERSION="' + meson.project_version() + '"'],
        dependencies : [
            model_dep,
            cz_core_dep,
            cz_skia_dep,
            cz_ream_dep,
            cz_kay_dep,
            cz_marco_dep,
            cz_heaven_dep,
            cz_services_dep,
            systemd_dep,
        ],
        install : true)

    install_data('data/org.cuarzo.Calendar.desktop',
        install_dir : get_option('datadir') / 'applications')

    # Its icon, today's date (e.g. in the dock): an icon plugin, loaded by the apps that show it
    # (see CZ/AssetBroker/ABIconPlugin.h), named after the app id
    cz_ab_dep = dependency('cz-asset-broker', fallback : ['cz-asset-broker', 'cz_asset_broker_dep'])

    shared_module(
        'org.cuarzo.Calendar',
        sources : ['src/IconPlugin/CalendarIcon.cpp'],
        dependencies : [cz_ab_dep, cz_core_dep, cz_skia_dep, cz_ream_dep],
        gnu_symbol_visibility : 'hidden', # Only cz_ab_icon_plugin()
        name_prefix : '',
        install : true,
        install_dir : cz_ab_dep.get_variable(pkgconfig : 'iconplugindir', internal : 'iconplugindir'))
endif

# -------------- TESTS --------------

test('model', executable('cz-calendar-model-tests', 'tests/model-tests.cpp', dependencies : [model_dep], install : false))
