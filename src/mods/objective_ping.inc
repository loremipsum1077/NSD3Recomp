// Appended to the decomp's X/Client/UserInterface/Interface/UIMinimap.cpp by patches/X/Client/UserInterface/Interface/UIMinimap.cpp.patch.
//
// Objective ping (setting objective_ping): picks where to point, best first:
//   3  the objective marker the server sets for the minimap's objective arrow (tObjectiveMarker),
//   2  the nearest actor the minimap knows that is a quest objective or quest monster, or has a
//      conversation for this player (the "!" over quest givers): bounty targets, campaign NPCs,
//   1  the nearest quest marker of the server's map markers.
// Plain map markers (vendors, waypoints) are left out, so towns don't chime at every stall.
#include "X/Client/Sound/Sound.h"
#include <stdio.h>
#include <math.h>
#ifdef D3_NO_SWITCH
#include "campaign_qa.inc"
#endif
void D3ModObjectivePing()
{
#ifdef D3_NO_SWITCH
    CampaignTick();
    AITeammates::Tick();
#endif
    if (!d3_mod_on("objective_ping") || !sgtMinimapGlobals)
        return;
    static uint32 s_dwNext;
    const uint32 dwNow = CGameGetClientTicks();
    if ((int32)(s_dwNext - dwNow) > 0 && s_dwNext - dwNow < 600)
        return;
    s_dwNext = dwNow + 180;
    ActorCommonData * ptACDPlayer = ACDTryToGet(LocalPlayerACDGet());
    const RActor * ptRActorPlayer = RActorTryToGet(LocalPlayerRActorGet());
    Player * ptPlayer = LocalPlayerGet();
    if (!ptACDPlayer || !ptRActorPlayer || !ptPlayer)
        return;
    const WorldPlace tPlayerLoc = ptACDPlayer->GetPlace();
    const SWorldID idSWorld = CGameGetCurrentSWorldID();

    int nBestTier = 0;
    float flBestSq = 0.0f;
    Vector3D wpBest;
    auto consider = [&](int nTier, const Vector3D & wp)
    {
        const float dx = wp.x - tPlayerLoc.wp.x, dy = wp.y - tPlayerLoc.wp.y;
        const float flSq = dx * dx + dy * dy;
        if (nTier > nBestTier || (nTier == nBestTier && flSq < flBestSq))
        {
            nBestTier = nTier;
            flBestSq = flSq;
            wpBest = wp;
        }
    };

    if (sgtMinimapGlobals->tObjectiveMarker.tPlace.idSWorld == idSWorld)
        consider(3, sgtMinimapGlobals->tObjectiveMarker.tPlace.wp);

    if (sgtMinimapGlobals->ptListMarkers)
    {
        const int32 nPlayerIndex = ptPlayer->nPlayerIndex;
        POS pos = sgtMinimapGlobals->ptListMarkers->GetHeadPosition();
        while (pos)
        {
            const ACDNetworkName ann = (ACDNetworkName)sgtMinimapGlobals->ptListMarkers->GetNext(pos);
            const ActorCommonData * ptACD = ACDTryToGet(ACDFromANN(ann));
            if (!ptACD || ptACD == ptACDPlayer || ptACD->GetLocationType() != AL_WORLD)
                continue;
            const WorldPlace tPlace = ptACD->GetPlace();
            if (tPlace.idSWorld != idSWorld)
                continue;
            if (ptACD->IsMonster() && !ptACD->fIsAlive)
                continue;
            if (sIsQuestActor(ptACD) || sHasConversation(ptACD, nPlayerIndex))
                consider(2, tPlace.wp);
        }
    }

    if (sgtMinimapGlobals->ptListServerMarkers)
    {
        MarkerInfoList * ptList = sgtMinimapGlobals->ptListServerMarkers;
        POS pos = ptList->GetStartAssoc();
        uint32 nKey;
        MarkerInfo tMarker;
        while (pos)
        {
            ptList->GetNextAssoc(pos, nKey, tMarker);
            if (tMarker.tPlace.idSWorld == idSWorld && !tMarker.m_bIsPing && tMarker.m_snoQuestSource != SNO_NONE)
                consider(1, tMarker.tPlace.wp);
        }
    }

    static int s_nLogged = -1;
    if (s_nLogged != nBestTier)
    {
        s_nLogged = nBestTier;
        static const char * const kWhat[] = {"nothing to point at", "a quest map marker", "a quest actor or speaker",
                                             "the objective marker"};
        fprintf(stderr, "objective ping: %s\n", kWhat[nBestTier]);
    }
    if (nBestTier == 0 || flBestSq < 6.0f * 6.0f)
        return;
    if (flBestSq < 30.0f * 30.0f)
        s_dwNext = dwNow + 90;
    const float flDist = sqrtf(flBestSq);
    const float flStep = flDist < 20.0f ? flDist : 20.0f;
    Vector3D wpSound = tPlayerLoc.wp;
    wpSound.x += (wpBest.x - tPlayerLoc.wp.x) / flDist * flStep;
    wpSound.y += (wpBest.y - tPlayerLoc.wp.y) / flDist * flStep;
    PlaySoundOptions tOptions;
    tOptions.eContext = ptRActorPlayer->eContext;
    tOptions.pwp = &wpSound;
    SoundManager::PlaySound(GlobalSNOGet(GLOBALSNO_SOUND_COLLECTIBLE_LANDING), tOptions);
}
