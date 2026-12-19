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
TARGET = test_pealign

QT += core xml testlib

INCLUDEPATH += $$absolute_path(../../../src)
INCLUDEPATH += $$absolute_path(../../../src/partseditor)

# R3: the pure drag-in alignment / snapping core. Like test_peunits, this suite links ONLY the pure units
# (pealign + peunits for the mil<->px scale it delegates to) -- no widgets, no DOM. The snap decision is
# what must be golden-tested exactly; the editor's wiring of it is covered by test_pesvgeditor, which does
# link the widget stack.
#
# The test class is declared inside test_pealign.cpp (AGENTS.md 5): CONFIG += testcase mocs the SOURCE, so
# a Q_OBJECT in a sibling header emits no .moc rule and the build dies with "No rule to make target
# test_pealign.moc". Every other source is an explicit $$absolute_path() entry -- never mix a relative
# $$files() self-glob with absolute entries (duplicate moc object rules break only the aggregate -j build).
SOURCES += test_pealign.cpp
SOURCES += $$absolute_path(../../../src/partseditor/pealign.cpp)
SOURCES += $$absolute_path(../../../src/partseditor/peunits.cpp)

HEADERS += $$absolute_path(../../../src/partseditor/pealign.h)
HEADERS += $$absolute_path(../../../src/partseditor/peunits.h)
