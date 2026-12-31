# /*******************************************************************
# Part of the Fritzing project - http://fritzing.org
# Copyright (c) 2026 Fritzing
#
# Fritzing is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
#
# Fritzing is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the GNU
# General Public License for more details.
#
# You should have received a copy of the GNU General Public License
# along with Fritzing. If not, see <http://www.gnu.org/licenses/>.
# ********************************************************************/

CONFIG += c++17
CONFIG += testcase
TARGET = test_pickandplace

# QTransform is Qt Gui math; no widgets, no svg, no platform plugin (QTEST_GUILESS_MAIN).
QT += core gui testlib

INCLUDEPATH += $$absolute_path(../../../src)

# The Q_OBJECT test class is declared inside test_pickandplace.cpp so that CONFIG += testcase emits
# the in-source .moc rule (AGENTS.md 5). Every other entry is $$absolute_path() for the same reason:
# mixing a relative $$files() self-glob with absolute entries makes qmake emit duplicate moc object
# rules, which breaks only the aggregate -j build and passes in isolation.
#
# The suite links ONLY the pure pick-and-place contract. It deliberately does NOT link
# gerbergenerator.cpp: that pulls in QSvgRenderer, the sketch widgets and the whole item/connector
# graph, which a headless golden unit of a file format has no business needing.
SOURCES += test_pickandplace.cpp
SOURCES += $$absolute_path(../../../src/svg/pickandplace.cpp)

HEADERS += $$absolute_path(../../../src/svg/pickandplace.h)
