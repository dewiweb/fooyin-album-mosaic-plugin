cmake_minimum_required(VERSION 3.14)

project(
    albummosaicplugin
    VERSION 2.2.2
    DESCRIPTION "Album Mosaic Plugin for Fooyin - iTunes style album art display"
    HOMEPAGE_URL "https://github.com/dewiweb/fooyin-album-mosaic-plugin"
    LANGUAGES CXX
)

set(CMAKE_AUTOMOC ON)
set(CMAKE_AUTOUIC ON)

find_package(Fooyin)

create_fooyin_plugin(
    albummosaicplugin
    DEPENDS Fooyin::Gui Fooyin::Core
    SOURCES albummosaicplugin.cpp
            albummosaicplugin.h
            mosaicwidgetbase.cpp
            mosaicwidgetbase.h
            mosaicwidgetbase_anim.cpp
            mosaicwidgetbase_paint.cpp
            albummosaicwidget.cpp
            albummosaicwidget.h
            artistmosaicwidget.cpp
            artistmosaicwidget.h
            mosaicsettingsdialog.cpp
            mosaicsettingsdialog.h
            artistcoverdownloader.cpp
            artistcoverdownloader.h
            artistcoverpaths.h
            mosaiclogging.h
)
