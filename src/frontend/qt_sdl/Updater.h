/*
    Copyright 2016-2025 melonDS team

    This file is part of melonDS.

    melonDS is free software: you can redistribute it and/or modify it under
    the terms of the GNU General Public License as published by the Free
    Software Foundation, either version 3 of the License, or (at your option)
    any later version.

    melonDS is distributed in the hope that it will be useful, but WITHOUT ANY
    WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
    FOR A PARTICULAR PURPOSE. See the GNU General Public License for more details.

    You should have received a copy of the GNU General Public License along
    with melonDS. If not, see http://www.gnu.org/licenses/.
*/

#ifndef UPDATER_H
#define UPDATER_H

// version of this melonDS+ build; releases on GitHub are tagged v<version>
#define MELONDSPLUS_VERSION "0.2.0-beta"

class QWidget;

// Updates melonDS+ from its GitHub releases: finds a newer release, downloads
// its melonDS+.exe, swaps it in place of the running exe and restarts.
namespace Updater
{

// call first thing in main(): waits for the old instance after an update,
// and removes the exe it left behind
void startup();

// manual: also say so when there is no update, or when the check fails
void check(QWidget* parent, bool manual);

}

#endif
