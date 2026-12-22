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

#ifndef DISCORDPRESENCE_H
#define DISCORDPRESENCE_H

#include <QString>

// Shows "Playing melonDS+" on Discord, with the running game (or "In the menus") below it.
// Talks to the Discord client through its local IPC pipe; does nothing when
// Discord is not running.
namespace DiscordPresence
{

void setEnabled(bool enabled);

// line shown under "melonDS+"; clearGame() shows "In the menus" instead
void setGame(const QString& game);
void clearGame();

void shutdown();

}

#endif
