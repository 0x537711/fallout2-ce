/* This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at https://mozilla.org/MPL/2.0/. */

// Camera commands (K01, architecture §3.9): FGP_CMD_SCROLL_MAP, FGP_CMD_SCROLL_PX and
// FGP_CMD_CENTER_ON. The engine does not follow the player by itself; the library decides when to
// scroll and these move the view centre with the engine's own limits.

#include "gamepad_internal.h"

#if FALLOUT_GAMEPAD

#include <stdlib.h>

#include "../debug.h"
#include "../game_mouse.h"
#include "../map.h"
#include "../map_edge.h"
#include "../object.h"
#include "../tile.h"

namespace fallout {

namespace {

    GamepadCameraStats gStats;

    // One scroll step: the screen offset of mapScroll (32 px per x step, 24 px per y step).
    // flags: 0, or TILE_SET_CENTER_FLAG_SMOOTH for the px path (the view stays put and the
    // residual takes the jump, tile.cc tileSetCenter).
    bool scrollStep(int sx, int sy, int flags)
    {
        int cx;
        int cy;
        if (tileToScreenXY(gCenterTile, &cx, &cy) != 0) {
            return false;
        }
        const int tile = tileFromScreenXY(cx + sx * 32 + 16, cy + sy * 24 + 8);
        if (tile == -1) {
            return false;
        }
        // flags 0 or SMOOTH = a scroll: the same limits mapScroll obeys (scroll limiting around
        // the dude, EDG zone bounds, scroll blockers, the legacy border). tileSetCenter also
        // returns -1 after an EDG boundary redraw that did move the centre, so compare the centre.
        const int before = gCenterTile;
        tileSetCenter(tile, flags);
        return gCenterTile != before;
    }

    // FGP_CMD_SCROLL_PX (smooth-camera design, "Engine > 3. Adapter"). Per axis, u is the view's
    // position relative to the centre tile's grid position G: u = -residual (the residual is
    // what tile.cc adds to the origin; the view moving right by d lowers it by d). The view
    // always lies on the segment between G (u = 0) and the previous centre O (u = otherU), both
    // positions the engine accepted. Moving inside the segment is free; to go past an endpoint
    // the centre first steps onto it (if it isn't G), then on from it, each with
    // TILE_SET_CENTER_FLAG_SMOOTH so the step itself doesn't move the view. A refused step
    // clamps the axis at the endpoint the view has reached.
    // O is dropped whenever the view sits on G: a view resting on G asks the engine again before
    // entering either neighbouring segment (scroll limiting depends on where the dude is now).
    struct PxAxis {
        bool otherValid = false; // O known (else the segment is G alone)
        int otherU = 0;
        // O came from a step on this axis (a whole step away). An O made by the other axis' step
        // (an EDG alignment offset, less than a step) bounds the segment but is never normalised
        // onto: that would take a whole step to an unrelated tile.
        bool ownStep = false;
    };
    PxAxis gPxX;
    PxAxis gPxY;
    int gPxCentre = -1; // the centre tile gPxX/gPxY were recorded for

    // The shift taken so far this command and not yet applied (tileSmoothScrollShift).
    int gPxPendX = 0;
    int gPxPendY = 0;

    void pxFlush()
    {
        if (gPxPendX != 0 || gPxPendY != 0) {
            tileSmoothScrollShift(gPxPendX, gPxPendY);
            gPxPendX = 0;
            gPxPendY = 0;
        }
    }

    // The view's u on both axes, counting the pending shift.
    void pxViewU(int* ux, int* uy)
    {
        int rx;
        int ry;
        tileSmoothScrollGetOffset(&rx, &ry);
        *ux = -rx + gPxPendX;
        *uy = -ry + gPxPendY;
    }

    // One view-neutral SMOOTH step of the centre along one axis (s = +-1), with the O bookkeeping.
    // *jump: how far the step moved the view's u on that axis (minus the step, give or take EDG
    // alignment). Returns false when the engine refused it (nothing changed).
    bool pxStep(bool horizontal, int s, int* jump)
    {
        PxAxis& ax = horizontal ? gPxX : gPxY;
        PxAxis& other = horizontal ? gPxY : gPxX;
        int before[2];
        pxViewU(&before[0], &before[1]);
        if (!scrollStep(horizontal ? s : 0, horizontal ? 0 : s, TILE_SET_CENTER_FLAG_SMOOTH)) {
            return false;
        }
        int after[2];
        pxViewU(&after[0], &after[1]);
        // In the new centre's frame the old centre lies where the view was (u = 0 there before)
        // shifted by the jump; the jump on the other axis moves its O the same way.
        *jump = horizontal ? after[0] - before[0] : after[1] - before[1];
        const int otherJump = horizontal ? after[1] - before[1] : after[0] - before[0];
        ax.otherValid = true;
        ax.otherU = *jump;
        ax.ownStep = true;
        if (otherJump != 0) {
            gStats.pxCrossJumps++;
            debugPrint("[fgp] SCROLL_PX: %s step jumped the other axis by %d (O %s)\n", horizontal ? "x" : "y",
                otherJump, other.otherValid ? "shifted" : "created");
        }
        if (other.otherValid) {
            other.otherU += otherJump;
        } else if (otherJump != 0) {
            // The old centre is the only accepted position the other axis knows besides G.
            other.otherValid = true;
            other.otherU = otherJump;
            other.ownStep = false;
        }
        gPxCentre = gCenterTile;
        return true;
    }

    // A view that ends exactly on O sits on a grid position with the centre still on G (residual
    // a whole step). Step the centre onto O, view-neutral, so the centre matches the view and the
    // residual on that axis is 0 (the library's settle and the next vanilla scroll both assume
    // that). Only an O from this axis' own step (ownStep). Refused (scroll limiting moves with
    // the dude): left as is and counted; it is tried again on every command while the view rests
    // there. It runs even on a command that moved nothing, so the centre can change while the
    // command returns 0. Returns true when it stepped.
    bool pxNormalise(bool horizontal)
    {
        PxAxis& ax = horizontal ? gPxX : gPxY;
        int ux;
        int uy;
        pxViewU(&ux, &uy);
        const int u = horizontal ? ux : uy;
        if (!ax.otherValid || !ax.ownStep || ax.otherU == 0 || u != ax.otherU) {
            return false;
        }
        int jump;
        if (!pxStep(horizontal, ax.otherU > 0 ? 1 : -1, &jump)) {
            gStats.pxNormaliseRefused++;
            return false;
        }
        gStats.pxNormalised++;
        return true;
    }

    // Moves the view by up to d px along one axis (x if horizontal). Returns the px placed.
    int pxMoveAxis(bool horizontal, int d)
    {
        const int s = d > 0 ? 1 : -1;
        int left = abs(d);
        int placed = 0;
        PxAxis& ax = horizontal ? gPxX : gPxY;
        int& pend = horizontal ? gPxPendX : gPxPendY;
        while (left > 0) {
            int ux;
            int uy;
            pxViewU(&ux, &uy);
            const int u = horizontal ? ux : uy;
            if (u == 0) {
                ax.otherValid = false;
            }
            const int otherU = ax.otherValid ? ax.otherU : 0;
            // The segment's end in the direction of travel.
            const int end = s > 0 ? (otherU > 0 ? otherU : 0) : (otherU < 0 ? otherU : 0);
            const int room = (end - u) * s;
            if (room > 0) {
                const int take = room < left ? room : left;
                pend += take * s;
                placed += take * s;
                left -= take;
                continue;
            }
            // At (or, defensively, past) the end: step the centre that way. The step adds a
            // whole tile to the residual; keep the real residual far from tile.cc's
            // kTileSmoothMaxResidual on very large moves.
            if (abs(gPxPendX) > 1024 || abs(gPxPendY) > 1024) {
                pxFlush();
            }
            int jump;
            if (!pxStep(horizontal, s, &jump)) {
                break; // refused: the view stays on the end it reached
            }
            if (jump * s >= 0) {
                break; // the step did not put the view behind the new centre: never loop
            }
        }
        return placed;
    }

    // Returns 1 when the view moved on either axis.
    int scrollPx(int dx, int dy)
    {
        // Per-tick moves are a few px; the clamp keeps abs() defined (INT_MIN).
        dx = dx < -4096 ? -4096 : (dx > 4096 ? 4096 : dx);
        dy = dy < -4096 ? -4096 : (dy > 4096 ? 4096 : dy);
        // A snapping tileSetCenter since the last command (mouse, keyboard, Home, scripts,
        // loads, CENTER_ON) zeroed the residual and ended external mode: O is gone.
        if (!tileSmoothScrollIsExternal() || gCenterTile != gPxCentre) {
            gPxX = PxAxis();
            gPxY = PxAxis();
            gPxCentre = gCenterTile;
        }
        gPxPendX = 0;
        gPxPendY = 0;
        // External before any SMOOTH step: the decay ticker must never glide a pad residual.
        tileSmoothScrollSetExternal(true);
        // Each axis on its own: a refused axis never blocks the other (slides along an edge).
        const int doneX = dx != 0 ? pxMoveAxis(true, dx) : 0;
        const int doneY = dy != 0 ? pxMoveAxis(false, dy) : 0;
        // A view resting exactly on O gets the centre stepped onto it. A y step can jump x (EDG
        // alignment), so x is looked at again after one.
        pxNormalise(true);
        if (pxNormalise(false)) {
            pxNormalise(true);
        }
        gStats.pxScrolls++;
        gStats.pxLastDx = dx;
        gStats.pxLastDy = dy;
        gStats.pxLastDoneX = doneX;
        gStats.pxLastDoneY = doneY;
        pxFlush(); // the pending shift is exactly (doneX, doneY)
        // Expected bound: a whole step (a refused normalise leaves one) plus the largest EDG
        // alignment jump a step can add (map_edge.cc maxTile*Alignment). Not an invariant the
        // adapter can enforce (the engine refuses steps as it likes), so counted and logged.
        int rx;
        int ry;
        tileSmoothScrollGetOffset(&rx, &ry);
        if (abs(rx) > 32 + mapEdgeGetMaxTileXAlignment() || abs(ry) > 24 + mapEdgeGetMaxTileYAlignment()) {
            gStats.pxResidualOver++;
            debugPrint("[fgp] SCROLL_PX: residual (%d, %d) past step + max EDG alignment (%d, %d)\n", rx, ry,
                32 + mapEdgeGetMaxTileXAlignment(), 24 + mapEdgeGetMaxTileYAlignment());
        }
        if (doneX == 0 && doneY == 0) {
            gStats.pxRefused++;
            return 0;
        }
        gameMouseObjectsHide(); // as SCROLL_MAP; the game mouse shows them again on its next update
        return 1;
    }

} // namespace

const GamepadCameraStats& gamepadCameraStats()
{
    return gStats;
}

int gamepadCameraPerform(const fgp_command* cmd)
{
    if (gDude == nullptr || static_cast<int>(mapGetCurrentMap()) < 0 || !tileIsValid(gDude->tile)) {
        return 0;
    }
    switch (cmd->type) {
    case FGP_CMD_SCROLL_MAP: {
        // mapScroll does one step at a time and rate-limits itself to one per 33 ms, so a
        // multi-step request steps the centre here and redraws once. Per step: both axes, else
        // the free one alone (sliding along a limit), else stop.
        const int dx = cmd->arg;
        const int dy = cmd->arg2;
        const int n = abs(dx) > abs(dy) ? abs(dx) : abs(dy);
        if (n == 0 || n > 64) {
            return 0;
        }
        gStats.scrolls++;
        gStats.lastFrom = gCenterTile;
        int doneX = 0;
        int doneY = 0;
        for (int i = 0; i < n; i++) {
            const int sx = i < abs(dx) ? (dx > 0 ? 1 : -1) : 0;
            const int sy = i < abs(dy) ? (dy > 0 ? 1 : -1) : 0;
            if ((sx != 0 || sy != 0) && scrollStep(sx, sy, 0)) {
                doneX += sx;
                doneY += sy;
            } else if (sx != 0 && sy != 0 && scrollStep(sx, 0, 0)) {
                doneX += sx;
            } else if (sx != 0 && sy != 0 && scrollStep(0, sy, 0)) {
                doneY += sy;
            } else {
                break;
            }
        }
        gStats.lastDx = dx;
        gStats.lastDy = dy;
        gStats.lastDoneX = doneX;
        gStats.lastDoneY = doneY;
        if (doneX == 0 && doneY == 0) {
            gStats.refused++;
            return 0;
        }
        gameMouseObjectsHide(); // as mapScroll; the game mouse shows them again on its next update
        tileWindowRefresh();
        return 1;
    }
#if FGP_API_VERSION >= 6
    case FGP_CMD_SCROLL_PX:
        return scrollPx(cmd->arg, cmd->arg2);
#endif
    case FGP_CMD_CENTER_ON: {
        const int tile = cmd->arg == -1 ? gDude->tile : cmd->arg;
        if (!tileIsValid(tile)) {
            return 0;
        }
        gStats.centers++;
        gStats.lastFrom = gCenterTile;
        // A forced centre (flags != 0): EDG clamps instead of refusing, as on map load.
        const int rc = tileSetCenter(tile, TILE_SET_CENTER_REFRESH_WINDOW);
        gStats.lastCenterTile = tile;
        gStats.lastCenterResult = rc;
        // tileSetCenter returns -1 after an EDG boundary redraw that did move the centre.
        return gCenterTile != gStats.lastFrom || gCenterTile == tile ? 1 : 0;
    }
    default:
        return 0;
    }
}

} // namespace fallout

#endif
