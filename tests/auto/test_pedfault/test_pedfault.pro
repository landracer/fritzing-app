# /*******************************************************************
# Part of the Fritzing project - http://fritzing.org
# Copyright (c) 2026 Fritzing
# Fritzing is free software: you can redistribute it and/or modify
# it under the terms of the GNU General Public License as published by
# the Free Software Foundation, either version 3 of the License, or
# (at your option) any later version.
# Fritzing is distributed in the hope that it will be useful,
# but WITHOUT ANY WARRANTY; without even the implied warranty of
# MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE. See the
# GNU General Public License for more details.
# You should have received a copy of the GNU General Public License
# along with Fritzing. If not, see <http://www.gnu.org/licenses/>.
# ********************************************************************/

CONFIG += c++17
CONFIG += testcase
TARGET = test_pedfault

QT += core xml testlib

INCLUDEPATH += $$absolute_path(../../../src)
INCLUDEPATH += $$absolute_path(../../../src/partseditor)

# The test class is declared inside test_pedfault.cpp: QtTest's "testcase" config generates the in-source
# test_pedfault.moc by moc'ing the TEST SOURCE, so a Q_OBJECT that lives only in a sibling header is never
# scanned and the aggregate build dies with "No rule to make target 'test_pedfault.moc'". Every other
# source is $$absolute_path() per the qmake path-keying hazard in AGENTS.md 5.
SOURCES += test_pedfault.cpp

# Deliberately core+xml only: PEMainWindow is NOT linked. It pulls in the whole application (reference
# model, sketch widgets, ViewLayer's statics), and a headless unit test cannot host it. The default-part
# id is therefore read straight out of PEMainWindow's own source text -- so this suite still fails the
# moment the id drifts, without needing to instantiate the window.
