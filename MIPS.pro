#-------------------------------------------------
#
# Project created by QtCreator 2015-06-27T10:54:52
#
#-------------------------------------------------
QT       += core
QT       += gui
QT       += serialport
QT       += network
QT       += widgets printsupport
lessThan(QT_MAJOR_VERSION, 6):    QT += script
#greaterThan(QT_MAJOR_VERSION, 5): QT += core5compat
greaterThan(QT_MAJOR_VERSION, 5): QT += qml
QT       += serialbus serialport widgets
APP_VERSION = 2.25-dev
DEFINES += APP_VERSION=\\\"$$APP_VERSION\\\"
# GitHub Actions sets GITHUB_SHA to the commit being built; the About box shows it.
# It is not set on a local build, which the About box shows as "local build".
BUILD_COMMIT = $$(GITHUB_SHA)
!isEmpty(BUILD_COMMIT): DEFINES += BUILD_COMMIT=\\\"$$BUILD_COMMIT\\\"
# Development builds find gsc.py (the Device Scripts compiler) in the source tree.
DEFINES += GSC_SOURCE_DIR=\\\"$$PWD/tools/gsc\\\"
win32:RC_ICONS += GAACElogo.ico
ICON = GAACElogo.icns
greaterThan(QT_MAJOR_VERSION, 4): QT += widgets
TARGET = MIPS
TEMPLATE = app
CONFIG += shared
SOURCES += main.cpp connection.cpp fileops.cpp\
    Utilities.cpp \
    aboutdialog.cpp \
    dcbgroups.cpp \
    mips.cpp \
    console.cpp \
    modbus.cpp \
    settingsdialog.cpp \
    ringbuffer.cpp \
    pse.cpp \
    comms.cpp \
    twave.cpp \
    dcbias.cpp \
    dio.cpp \
    rfdriver.cpp \
    psg.cpp \
    program.cpp \
    help.cpp \
    arb.cpp \
    faims.cpp \
    filament.cpp \
    arbwaveformedit.cpp \
    qcustomplot.cpp \
    psviewer.cpp \
    adc.cpp \
    controlpanel.cpp \
    mipscomms.cpp \
    cmdlineapp.cpp \
    cdirselectiondlg.cpp \
    scriptingconsole.cpp \
    devicescript.cpp \
    codeeditor.cpp \
    gscrunner.cpp \
    devicescriptdialog.cpp \
    devicescriptproto.cpp \
    rfamp.cpp \
    quadscanreader.cpp \
    tcpserver.cpp \
    timinggenerator.cpp acquiredata.cpp timingcontrol.cpp eventcontrol.cpp \
    compressor.cpp \
    properties.cpp \
    plot.cpp \
    device.cpp \
    zmqworker.cpp \
    textlabel.cpp shutdown.cpp saveload.cpp cpbutton.cpp dacchannel.cpp esi.cpp \
    ccontrol.cpp cpanel.cpp statuslight.cpp textmessage.cpp table.cpp slider.cpp \
    cfgexpander.cpp cfgchecker.cpp cfgmessages.cpp positiontool.cpp \
    GAACEDiscovery.cpp
HEADERS  += mips.h \
    Utilities.h \
    aboutdialog.h \
    console.h \
    dcbgroups.h \
    modbus.h \
    settingsdialog.h \
    ringbuffer.h \
    pse.h \
    comms.h \
    twave.h \
    dcbias.h \
    dio.h \
    rfdriver.h \
    psg.h \
    program.h \
    help.h \
    arb.h \
    faims.h \
    filament.h \
    arbwaveformedit.h \
    qcustomplot.h \
    psviewer.h \
    adc.h \
    controlpanel.h \
    mipscomms.h \
    cmdlineapp.h \
    cdirselectiondlg.h \
    scriptingconsole.h \
    devicescript.h \
    codeeditor.h \
    gscrunner.h \
    devicescriptdialog.h \
    devicescriptproto.h \
    rfamp.h \
    quadscanreader.h \
    tcpserver.h \
    timinggenerator.h \
    compressor.h \
    properties.h \
    plot.h \
    device.h \
    zmqworker.h \
    textlabel.h shutdown.h saveload.h cpbutton.h dacchannel.h esi.h \
    ccontrol.h cpanel.h statuslight.h textmessage.h table.h slider.h \
    cfgexpander.h cfgchecker.h cfgmessages.h positiontool.h \
    GAACEDiscovery.h
FORMS    += mips.ui \
    settingsdialog.ui \
    aboutdialog.ui \
    pse.ui \
    help.ui \
    arbwaveformedit.ui \
    psviewer.ui \
    controlpanel.ui \
    mipscomms.ui \
    cmdlineapp.ui \
    scriptingconsole.ui \
    rfamp.ui \
    timinggenerator.ui \
    compressor.ui \
    properties.ui \
    plot.ui
RESOURCES += \
    files.qrc
#QMAKE_APPLE_DEVICE_ARCHS = x86_64 arm64
QMAKE_APPLE_DEVICE_ARCHS = arm64

# macOS Homebrew paths
macx {
    INCLUDEPATH += /opt/homebrew/include
    LIBS += -L/opt/homebrew/lib -lzmq
    QMAKE_TARGET_BUNDLE_PREFIX = com.gaacustom
    QMAKE_BUNDLE = MIPS
    QMAKE_CXXFLAGS += -include arm_acle.h
    # AGL was removed in the macOS 26 SDK; Qt 6.8.2's mkspec still requests it
    QMAKE_LIBS_OPENGL = -framework OpenGL
}

# Windows vcpkg paths
win32 {
    INCLUDEPATH += C:/vcpkg/installed/x64-windows/include
    LIBS += -LC:/vcpkg/installed/x64-windows/lib -llibzmq-mt-4_3_5
    LIBS += -lws2_32
}

# Linux: ZeroMQ from the distribution packages (libzmq3-dev / cppzmq)
unix:!macx {
    LIBS += -lzmq
}

# These two commands allow memory leak testing
#QMAKE_CXXFLAGS += -fsanitize=address -fno-omit-frame-pointer
#QMAKE_LFLAGS += -fsanitize=address
CONFIG+=sdk_no_version_check
#QMAKE_LFLAGS_WINDOWS = /SUBSYSTEM:WINDOWS,5.01
#QMAKE_CXXFLAGS *= "-Xpreprocessor -fopenmp"
#QMAKE_MAC_SDK = macosx15.2
DISTFILES += \
    Revision.md
    
macx {
    copyBossac.commands = mkdir -p $$OUT_PWD/$${TARGET}.app/Contents/MacOS && \
                          cp -f $$PWD/tools/bossac $$OUT_PWD/$${TARGET}.app/Contents/MacOS/bossac && \
                          chmod +x $$OUT_PWD/$${TARGET}.app/Contents/MacOS/bossac
    QMAKE_EXTRA_TARGETS += copyBossac
    POST_TARGETDEPS += copyBossac

    # The GAACE_Script compiler used by Tools -> Device Scripts (run with Python).
    copyGsc.commands = mkdir -p $$OUT_PWD/$${TARGET}.app/Contents/Resources && \
                       cp -f $$PWD/tools/gsc/gsc.py $$OUT_PWD/$${TARGET}.app/Contents/Resources/gsc.py
    QMAKE_EXTRA_TARGETS += copyGsc
    POST_TARGETDEPS += copyGsc

    # The Python runtime that runs gsc.py (fetched, not committed: run
    # tools/python/fetch_python.sh first; see tools/python/README.md). It has to be
    # in Contents/Resources: codesign rejects it in Contents/MacOS or Frameworks.
    # Without it the app falls back to a system python3.
    copyPython.commands = if [ -d $$PWD/tools/python/macos/python ]; then \
                              mkdir -p $$OUT_PWD/$${TARGET}.app/Contents/Resources/python && \
                              rsync -a --delete $$PWD/tools/python/macos/python/ $$OUT_PWD/$${TARGET}.app/Contents/Resources/python/; \
                          else \
                              echo \"note: no bundled Python (run tools/python/fetch_python.sh)\"; \
                          fi
    QMAKE_EXTRA_TARGETS += copyPython
    POST_TARGETDEPS += copyPython
}

win32 {
    copyBossac.commands = copy /Y $$shell_path($$PWD/tools/bossac.exe) $$shell_path($$OUT_PWD/release/bossac.exe)
    QMAKE_EXTRA_TARGETS += copyBossac
    POST_TARGETDEPS += copyBossac

    copyGsc.commands = copy /Y $$shell_path($$PWD/tools/gsc/gsc.py) $$shell_path($$OUT_PWD/release/gsc.py)
    QMAKE_EXTRA_TARGETS += copyGsc
    POST_TARGETDEPS += copyGsc

    # The Python runtime that runs gsc.py (fetched, not committed: run
    # tools\python\fetch_python.ps1 first; see tools/python/README.md).
    copyPython.commands = if exist $$shell_path($$PWD/tools/python/windows/python) xcopy /E /I /Y /Q $$shell_path($$PWD/tools/python/windows/python) $$shell_path($$OUT_PWD/release/python)
    QMAKE_EXTRA_TARGETS += copyPython
    POST_TARGETDEPS += copyPython
}
