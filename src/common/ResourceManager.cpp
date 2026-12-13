#include "ResourceManager.h"

#include "FileList.h"
#include "Game.h"
#include "GameModeType.h"
#include "GameValues.h"
#include "gfx.h"
#include "TilesetManager.h"
#include "Platform.h"
#include "path.h"
#include "gfx/Color.h"

#include <cstring>
#include <iostream>

namespace fs = std::filesystem;

namespace {
// The leftmost pixel of a sprite's line that isn't its color key; -1: none
int firstDrawn(SDL_Surface* surface, int y, Uint32 key)
{
    const int bytes = SDL_BYTESPERPIXEL(surface->format);
    if (y < 0 || y >= surface->h || bytes < 1 || bytes > 4 || !SDL_LockSurface(surface))
        return -1;
    const Uint8* line = static_cast<const Uint8*>(surface->pixels) + y * surface->pitch;
    int found = -1;
    for (int x = 0; x < surface->w && found < 0; x++) {
        Uint32 pixel = 0;
        memcpy(&pixel, line + x * bytes, static_cast<size_t>(bytes));    //(little-endian: PC and Xbox)
        if (pixel != key)
            found = x;
    }
    SDL_UnlockSurface(surface);
    return found;
}

// The menu pipes (menu_selectfield): the original art draws the highlighted one 8 pixels longer at
// each end than the others, popping out of the column. With the focus ring round it, it sticks out
// past the rows above and below; so its rows are made the others' length: 16 pixels of its middle
// left out, its ends kept. (A pack whose rows are already the same length is left as it is.)
void insetHighlightedPipes(gfxSprite& sprite)
{
    SDL_Surface* surface = sprite.getSurface();
    Uint32 key = 0;
    if (!surface || surface->w != 512 || surface->h < 64 || !SDL_GetSurfaceColorKey(surface, &key))
        return;
    SdlSurfacePtr copy(SDL_DuplicateSurface(surface));
    if (!copy)
        return;
    for (int row = 32; row + 32 <= surface->h; row += 32) {
        //(a highlighted row: under a normal one, 8 pixels to the left of it)
        if (firstDrawn(surface, row + 16, key) != 0 || firstDrawn(surface, row - 16, key) != 8)
            continue;
        const SDL_Rect whole {0, row, 512, 32};
        SDL_FillSurfaceRect(surface, &whole, key);
        SDL_Rect left {0, row, 248, 32};
        SDL_Rect leftTo {8, row, 248, 32};
        SDL_BlitSurface(copy.get(), &left, surface, &leftTo);
        SDL_Rect right {264, row, 248, 32};
        SDL_Rect rightTo {256, row, 248, 32};
        SDL_BlitSurface(copy.get(), &right, surface, &rightTo);
    }
}
} // namespace

static bool isAllBlack(const gfxSprite& sprite);

bool CResourceManager::LoadMenuSkin(short playerID, short skinID, short colorID, bool fLoadBothDirections)
{
    return LoadMenuSkin(playerID, skinlist->at(skinID).path, colorID, fLoadBothDirections);
}

bool CResourceManager::LoadMenuSkin(short playerID, const fs::path& path, short colorID, bool fLoadBothDirections)
{
    LoadedSpriteInfo new_info {
        .path = path,
        .colorScheme = colorID,
    };
    // We might not need to load again if all frames are present
    // STANDING_R and RUNNING_R is always loaded, so needs no check,
    // STANDING_L and RUNNING_L is loaded only when both directions are requested
    if (loaded_player_sprites[playerID] == new_info) {
        const bool both_dirs_present = spr_player[playerID][PGFX_STANDING_L] && spr_player[playerID][PGFX_RUNNING_L];
        const bool already_loaded = !fLoadBothDirections || both_dirs_present;
        if (already_loaded) {
            return true;
        }
    }

    try {
        spr_player[playerID] = gfx_loadmenuskin(path, colorID, fLoadBothDirections);
        loaded_player_sprites[playerID] = std::move(new_info);
        return true;
    } catch (const std::string& what) {
        std::cout << "ERROR: " << what << std::endl;
        return false;
    }
}

SpriteStrip CResourceManager::LoadFullSkin(const fs::path& path, short colorID)
{
    return gfx_loadfullskin(path, colorID);
}

SpriteStrip CResourceManager::LoadFullSkin(short skinID, short colorID)
{
    return gfx_loadfullskin(skinlist->at(skinID).path, colorID);
}

void CResourceManager::loadAllSprites() {
    const fs::path graphicspack = gamegraphicspacklist->currentPath();
    const auto builder = [&graphicspack](std::string_view relpath) {
        return ImageLoader(convertPath(relpath, graphicspack));
    };
    //(low memory: the matches' sprites and World mode's aren't loaded with the menus': they're loaded
    //when used, and the game loads the matches' before one starts, gfxSprite::loadGroup)
    const gfxSprite::LoadingGroup group(SpriteGroup::Game, platform::lowMemory());

    std::string shyguyPath = convertPath("gfx/packs/modeskins/shyguy.png", graphicspack);
    if (!FileExists(shyguyPath))
        shyguyPath = convertPath("gfx/packs/modeskins/shyguy.bmp", graphicspack);

    std::string chickenPath = convertPath("gfx/packs/modeskins/chicken.png", graphicspack);
    if (!FileExists(chickenPath))
        chickenPath = convertPath("gfx/packs/modeskins/chicken.bmp", graphicspack);

    std::string bobombPath = convertPath("gfx/packs/modeskins/bobomb.png", graphicspack);
    if (!FileExists(bobombPath))
        bobombPath = convertPath("gfx/packs/modeskins/bobomb.bmp", graphicspack);

    //The modes' skins (Shy Guy, the chicken, the Bob-omb), colored for each team as the players' skins
    //are: read at full color, outside the groups (in one, low memory reads the picture compacted to 16
    //bits, whose colors no longer match the palette's exactly: the Xbox showed them green)
    {
        const gfxSprite::LoadingGroup none(SpriteGroup::None);
        modeSkinShyguyPath = shyguyPath;
        modeSkinChickenPath = chickenPath;
        for (short k = 0; k < MAX_PLAYERS; k++) {
            //(low memory: Shy Guy's and the chicken's when their mode is played, prepareModeSkins)
            if (!platform::lowMemory()) {
                spr_shyguy[k] = LoadFullSkin(shyguyPath, k);
                spr_chocobo[k] = LoadFullSkin(chickenPath, k);
            }
            spr_bobomb[k] = LoadFullSkin(bobombPath, k);
        }
    }

    menu_survival = builder("gfx/packs/modeobjects/menu_survival.png").create();
    menu_stomp = builder("gfx/packs/modeobjects/menu_stomp.png").create();
    menu_egg = builder("gfx/packs/modeobjects/menu_egg.png").create();

    spr_clouds = builder("gfx/packs/eyecandy/cloud.png").withAlpha(255).withWrapping().create();
    spr_ghosts = builder("gfx/packs/eyecandy/ghost.png").withAlpha(128).withWrapping().create();
    spr_fish = builder("gfx/packs/eyecandy/fish.png").withAlpha(128).withWrapping().create();
    spr_leaves = builder("gfx/packs/eyecandy/leaves.png").withWrapping().create();
    spr_snow = builder("gfx/packs/eyecandy/snow.png").withWrapping().create();
    spr_rain = builder("gfx/packs/eyecandy/rain.png").withWrapping().create();

    spr_noteblock = builder("gfx/packs/blocks/noteblock.png").create();
    spr_breakableblock = builder("gfx/packs/blocks/breakableblock.png").create();
    spr_powerupblock = builder("gfx/packs/blocks/powerupblock.png").create();
    spr_donutblock = builder("gfx/packs/blocks/donutblock.png").create();
    spr_flipblock = builder("gfx/packs/blocks/flipblock.png").create();
    spr_bounceblock = builder("gfx/packs/blocks/bounceblock.png").create();
    spr_throwblock = builder("gfx/packs/blocks/throwblock.png").create();
    spr_switchblocks = builder("gfx/packs/blocks/switchblock.png").create();
    spr_viewblock = builder("gfx/packs/blocks/viewblock.png").create();
    spr_weaponbreakableblock = builder("gfx/packs/blocks/weaponbreakableblock.png").create();

    spr_spring = builder("gfx/packs/powerups/spring.png").withWrapping().create();
    spr_spike = builder("gfx/packs/powerups/spike.png").withWrapping().create();
    spr_kuriboshoe = builder("gfx/packs/powerups/kuriboshoe.png").withWrapping().create();
    spr_throwbox = builder("gfx/packs/powerups/throwbox.png").withWrapping().create();

    spr_tileanimation[0] = builder("gfx/packs/tilesets/tile_animation.png").create();
    spr_tileanimation[1] = builder("gfx/packs/tilesets/tile_animation_preview.png").create();
    spr_tileanimation[2] = builder("gfx/packs/tilesets/tile_animation_thumbnail.png").create();

    spr_blocks[0] = builder("gfx/packs/tilesets/blocks.png").create();
    spr_blocks[1] = builder("gfx/packs/tilesets/blocks_preview.png").create();
    spr_blocks[2] = builder("gfx/packs/tilesets/blocks_thumbnail.png").create();

    spr_unknowntile[0] = builder("gfx/packs/tilesets/unknown_tile.png").create();
    spr_unknowntile[1] = builder("gfx/packs/tilesets/unknown_tile_preview.png").create();
    spr_unknowntile[2] = builder("gfx/packs/tilesets/unknown_tile_thumbnail.png").create();

    spr_brokenyellowblock = builder("gfx/packs/eyecandy/brokenyellowblock.png").withWrapping().create();
    spr_brokenflipblock = builder("gfx/packs/eyecandy/brokenflipblock.png").withWrapping().create();
    spr_brokenblueblock = builder("gfx/packs/eyecandy/brokenblueblock.png").withWrapping().create();
    spr_brokengrayblock = builder("gfx/packs/eyecandy/brokengrayblock.png").withWrapping().create();

    spr_brokeniceblock = builder("gfx/packs/eyecandy/icecube.png").withWrapping().create();
    spr_iceblock = builder("gfx/packs/eyecandy/iceblock.png").withWrapping().create();

    spr_tanooki = builder("gfx/packs/powerups/tanooki.png").withWrapping().create();
    spr_statue = builder("gfx/packs/projectiles/statue.png").withWrapping().create();
    spr_starpowerup = builder("gfx/packs/powerups/starpowerup.png").withWrapping().create();
    spr_1uppowerup = builder("gfx/packs/powerups/1uppowerup.png").withWrapping().create();
    spr_2uppowerup = builder("gfx/packs/powerups/2uppowerup.png").withWrapping().create();
    spr_3uppowerup = builder("gfx/packs/powerups/3uppowerup.png").withWrapping().create();
    spr_5uppowerup = builder("gfx/packs/powerups/5uppowerup.png").withWrapping().create();
    spr_firepowerup = builder("gfx/packs/powerups/fireflower.png").withWrapping().create();
    spr_hammerpowerup = builder("gfx/packs/powerups/hammerpowerup.png").withWrapping().create();
    spr_icewandpowerup = builder("gfx/packs/powerups/icewandpowerup.png").withWrapping().create();
    spr_podobopowerup = builder("gfx/packs/powerups/podobopowerup.png").withWrapping().create();
    spr_poisonpowerup = builder("gfx/packs/powerups/poisonpowerup.png").withWrapping().create();
    spr_mysterymushroompowerup = builder("gfx/packs/powerups/mysterymushroom.png").withWrapping().create();
    spr_boomerangpowerup = builder("gfx/packs/powerups/boomerangpowerup.png").withWrapping().create();
    spr_clockpowerup = builder("gfx/packs/powerups/clockpowerup.png").withWrapping().create();
    spr_bobombpowerup = builder("gfx/packs/powerups/bobombpowerup.png").withWrapping().create();
    spr_powpowerup = builder("gfx/packs/powerups/powpowerup.png").withWrapping().create();
    spr_modpowerup = builder("gfx/packs/powerups/modpowerup.png").withWrapping().create();
    spr_bulletbillpowerup = builder("gfx/packs/powerups/bulletbillpowerup.png").withWrapping().create();
    spr_featherpowerup = builder("gfx/packs/powerups/featherpowerup.png").withWrapping().create();
    spr_leafpowerup = builder("gfx/packs/powerups/leafpowerup.png").withWrapping().create();
    spr_bombpowerup = builder("gfx/packs/powerups/bombpowerup.png").withWrapping().create();
    spr_pwingspowerup = builder("gfx/packs/powerups/pwings.png").withWrapping().create();

    spr_extraheartpowerup = builder("gfx/packs/powerups/heartpowerup.png").withWrapping().create();
    spr_extratimepowerup = builder("gfx/packs/powerups/extratimepowerup.png").withWrapping().create();
    spr_jailkeypowerup = builder("gfx/packs/powerups/jailkeypowerup.png").withWrapping().create();

    spr_secret1 = builder("gfx/packs/powerups/secret1.png").withWrapping().create();
    spr_secret2 = builder("gfx/packs/powerups/secret2.png").withWrapping().create();
    spr_secret3 = builder("gfx/packs/powerups/secret3.png").withWrapping().create();
    spr_secret4 = builder("gfx/packs/powerups/secret4.png").withWrapping().create();

    spr_shade[0] = builder("gfx/packs/eyecandy/shade1.png").withAlpha(64).create();
    spr_shade[1] = builder("gfx/packs/eyecandy/shade2.png").withAlpha(64).create();
    spr_shade[2] = builder("gfx/packs/eyecandy/shade3.png").withAlpha(64).create();
    spr_scorehearts = builder("gfx/packs/menu/score_hearts.png").create();
    spr_scorecards = builder("gfx/packs/menu/score_cards.png").create();
    spr_scorecoins = builder("gfx/packs/menu/score_coins.png").create();

    spr_timershade = builder("gfx/packs/eyecandy/timershade.png").withAlpha(64).create();
    spr_scoretext = builder("gfx/packs/fonts/score.png").create();
    spr_racetext = builder("gfx/packs/fonts/race.png").create();

    spr_crown = builder("gfx/packs/eyecandy/crown.png").withWrapping().create();
    spr_cape = builder("gfx/packs/eyecandy/cape.png").withWrapping().create();
    spr_tail = builder("gfx/packs/eyecandy/tail.png").withWrapping().create();
    spr_wings = builder("gfx/packs/eyecandy/wings.png").withWrapping().create();

    spr_warplock = builder("gfx/packs/eyecandy/warplock.png").create();
    spr_coinsparkle = builder("gfx/packs/eyecandy/coinsparks.png").withWrapping().create();
    spr_shinesparkle = builder("gfx/packs/eyecandy/shinesparks.png").withWrapping().create();
    spr_shellbounce = builder("gfx/packs/eyecandy/shellbounce.png").withWrapping().create();
    spr_superstomp = builder("gfx/packs/eyecandy/supersmash.png").withWrapping().create();

    spr_egg = builder("gfx/packs/modeobjects/egg.png").withWrapping().create();
    spr_eggnumbers = builder("gfx/packs/modeobjects/eggnumbers.png").withWrapping().create();
    spr_star = builder("gfx/packs/modeobjects/star.png").withWrapping().create();
    spr_flags = builder("gfx/packs/modeobjects/flags.png").withWrapping().create();
    spr_frenzycards = builder("gfx/packs/modeobjects/frenzycards.png").withWrapping().create();
    spr_collectcards = builder("gfx/packs/modeobjects/collectcards.png").withWrapping().create();

    spr_yoshi = builder("gfx/packs/modeobjects/yoshi.png").withWrapping().create();
    spr_coin = builder("gfx/packs/modeobjects/coin.png").withWrapping().create();
    spr_thwomp = builder("gfx/packs/modeobjects/thwomp.png").withWrapping().create();
    spr_podobo = builder("gfx/packs/modeobjects/podobo.png").create();
    spr_bowserfire = builder("gfx/packs/modeobjects/bowserfire.png").create();
    spr_areas = builder("gfx/packs/modeobjects/areas.png").create();
    spr_kingofthehillarea = builder("gfx/packs/modeobjects/kingofthehill.png").withAlpha(128).create();
    spr_jail = builder("gfx/packs/modeobjects/jail.png").withAlpha(160).withWrapping().create();
    spr_goomba = builder("gfx/packs/modeobjects/goomba.png").withWrapping().create();
    spr_goombadead = builder("gfx/packs/eyecandy/goombadead.png").withWrapping().create();
    spr_goombadeadflying = builder("gfx/packs/eyecandy/goombadeadflying.png").withWrapping().create();
    spr_koopa = builder("gfx/packs/modeobjects/koopa.png").withWrapping().create();
    spr_buzzybeetle = builder("gfx/packs/modeobjects/buzzybeetle.png").withWrapping().create();
    spr_spiny = builder("gfx/packs/modeobjects/spiny.png").withWrapping().create();
    spr_paragoomba = builder("gfx/packs/modeobjects/paragoomba.png").withWrapping().create();
    spr_parakoopa = builder("gfx/packs/modeobjects/parakoopa.png").withWrapping().create();
    spr_redparakoopa = builder("gfx/packs/modeobjects/redparakoopa.png").withWrapping().create();
    spr_redkoopa = builder("gfx/packs/modeobjects/redkoopa.png").withWrapping().create();
    spr_cheepcheep = builder("gfx/packs/modeobjects/cheepcheep.png").withWrapping().create();
    spr_cheepcheepdead = builder("gfx/packs/eyecandy/cheepcheepdead.png").withWrapping().create();

    spr_sledgebrothers = builder("gfx/packs/modeobjects/sledgebrothers.png").withWrapping().create();
    spr_sledgebrothersdead = builder("gfx/packs/eyecandy/sledgebrothersdead.png").withWrapping().create();

    spr_bulletbill = builder("gfx/packs/projectiles/bulletbill.png").create();
    spr_bulletbilldead = builder("gfx/packs/eyecandy/bulletbilldead.png").create();
    spr_chicken = builder("gfx/packs/modeobjects/chicken.png").withAlpha(160).withWrapping().create();
    spr_racegoal = builder("gfx/packs/modeobjects/racegoal.png").create();
    spr_pipegamebonus = builder("gfx/packs/modeobjects/pipeminigamebonuses.png").withWrapping().create();

    spr_phanto = builder("gfx/packs/modeobjects/phanto.png").withWrapping().create();
    spr_phantokey = builder("gfx/packs/modeobjects/key.png").withWrapping().create();

    spr_bonuschest = builder("gfx/packs/modeobjects/bonuschest.png").withWrapping().create();
    spr_teleportstar = builder("gfx/packs/eyecandy/teleportstar.png").create();

    spr_fireball = builder("gfx/packs/projectiles/fireball.png").withWrapping().create();
    spr_hammer = builder("gfx/packs/projectiles/hammer.png").withWrapping().create();
    spr_iceblast = builder("gfx/packs/projectiles/wandblast.png").withWrapping().create();
    spr_boomerang = builder("gfx/packs/projectiles/boomerang.png").withWrapping().create();
    spr_shell = builder("gfx/packs/projectiles/shell.png").withWrapping().create();
    spr_shelldead = builder("gfx/packs/eyecandy/shelldead.png").withWrapping().create();
    spr_blueblock = builder("gfx/packs/projectiles/throwblock.png").withWrapping().create();
    spr_bomb = builder("gfx/packs/projectiles/bomb.png").withWrapping().create();

    spr_superfireball = builder("gfx/packs/modeobjects/superfire.png").withWrapping().create();
    spr_sledgehammer = builder("gfx/packs/modeobjects/sledgehammer.png").withWrapping().create();

    spr_hazard_fireball[0] = builder("gfx/packs/hazards/fireball.png").withWrapping().create();
    spr_hazard_fireball[1] = builder("gfx/packs/hazards/fireball_preview.png").withWrapping().create();
    spr_hazard_fireball[2] = builder("gfx/packs/hazards/fireball_thumbnail.png").withWrapping().create();

    spr_hazard_rotodisc[0] = builder("gfx/packs/hazards/rotodisc.png").withWrapping().create();
    spr_hazard_rotodisc[1] = builder("gfx/packs/hazards/rotodisc_preview.png").withWrapping().create();
    spr_hazard_rotodisc[2] = builder("gfx/packs/hazards/rotodisc_thumbnail.png").withWrapping().create();

    spr_hazard_bulletbill[0] = builder("gfx/packs/hazards/bulletbill.png").create();
    spr_hazard_bulletbill[1] = builder("gfx/packs/hazards/bulletbill_preview.png").create();
    spr_hazard_bulletbill[2] = builder("gfx/packs/hazards/bulletbill_thumbnail.png").create();

    spr_hazard_flame[0] = builder("gfx/packs/hazards/flame.png").withWrapping().create();
    spr_hazard_flame[1] = builder("gfx/packs/hazards/flame_preview.png").withWrapping().create();
    spr_hazard_flame[2] = builder("gfx/packs/hazards/flame_thumbnail.png").withWrapping().create();

    spr_hazard_pirhanaplant[0] = builder("gfx/packs/hazards/pirhanaplant.png").withWrapping().create();
    spr_hazard_pirhanaplant[1] = builder("gfx/packs/hazards/pirhanaplant_preview.png").withWrapping().create();
    spr_hazard_pirhanaplant[2] = builder("gfx/packs/hazards/pirhanaplant_thumbnail.png").withWrapping().create();

    spr_hazard_bulletbilldead = builder("gfx/packs/hazards/bulletbilldead.png").create();

    spr_fireballexplosion = builder("gfx/packs/eyecandy/fireballexplosion.png").withAlpha(160).withWrapping().create();
    spr_frictionsmoke = builder("gfx/packs/eyecandy/frictionsmoke.png").withAlpha(160).withWrapping().create();
    spr_bobombsmoke = builder("gfx/packs/eyecandy/bobombsmoke.png").withAlpha(160).withWrapping().create();
    spr_explosion = builder("gfx/packs/eyecandy/explosion.png").withWrapping().create();
    spr_burnup = builder("gfx/packs/eyecandy/burnup.png").withAlpha(192).withWrapping().create();
    spr_fireworks = builder("gfx/packs/eyecandy/fireworks.png").withWrapping().create();
    spr_poof = builder("gfx/packs/eyecandy/poof.png").withWrapping().create();

    spr_spawnsmoke = builder("gfx/packs/eyecandy/spawnsmoke.png").withAlpha(128).withWrapping().create();
    spr_spawndoor = builder("gfx/packs/eyecandy/spawndoor.png").withWrapping().create();

    spr_bonus = builder("gfx/packs/eyecandy/bonus.png").withWrapping().create();
    spr_extralife = builder("gfx/packs/eyecandy/extralife.png").withWrapping().create();

    spr_windmeter = builder("gfx/packs/eyecandy/wind_meter.png").withAlpha(192).withWrapping().create();
    spr_overlayhole = builder("gfx/packs/eyecandy/overlayholes.png").withColorKey(RGB {0, 255, 0}).withWrapping().create();

    spr_award = builder("gfx/packs/awards/killsinrow.png").withAlpha(128).withWrapping().create();
    spr_awardsolid = builder("gfx/packs/awards/killsinrow.png").withWrapping().create();
    spr_awardsouls = builder("gfx/packs/awards/souls.png").withWrapping().create();
    spr_awardsoulspawn = builder("gfx/packs/awards/soulspawn.png").withWrapping().create();

    spr_awardkillsinrow = builder("gfx/packs/awards/killsinrownumbers.png").withWrapping().create();

    spr_flagbases = builder("gfx/packs/modeobjects/flagbases.png").withAlpha(160).withWrapping().create();
    spr_ownedtags = builder("gfx/packs/modeobjects/ownedtags.png").withAlpha(160).withWrapping().create();

    spr_storedpowerupsmall = builder("gfx/packs/powerups/small.png").withWrapping().create();
    spr_storedpoweruplarge = builder("gfx/packs/powerups/large.png").create();
    spr_powerupselector = builder("gfx/packs/awards/award.png").create();

    spr_abovearrows = builder("gfx/packs/eyecandy/abovearrows.png").withWrapping().create();
}

void CResourceManager::loadMenuGraphics()
{
    const fs::path graphicspack = menugraphicspacklist->currentPath();
    const auto builder = [&graphicspack](std::string_view relpath) {
        return ImageLoader(convertPath(relpath, graphicspack));
    };
    const gfxSprite::LoadingGroup group(SpriteGroup::Menu);

    {
        //(read after loading, its pixels: full color, outside the groups)
        const gfxSprite::LoadingGroup none(SpriteGroup::None);
        menu_shade = builder("gfx/packs/menu/menu_shade.png").withAlpha(App::menuTransparency).withChangingAlpha().withoutColorKey().create();
    }
    menu_shade_black = isAllBlack(menu_shade);
    //(low memory, plain black: never drawn, the screen darkened where it is instead (drawShade), so
    //its 600 KB go. Else checked: now compact, as the other images; it's drawn from only)
    if (menu_shade_black && platform::lowMemory())
        menu_shade = gfxSprite();
    else if (SDL_Surface* small = platform::compactSurface(menu_shade.getSurface()))
        menu_shade = gfxSprite(SdlSurfacePtr(small), std::nullopt);
    m_menuShadePath = convertPath("gfx/packs/menu/menu_shade.png", graphicspack);

    spr_scoreboard = builder("gfx/packs/menu/scoreboard.png").create();
    menu_slider_bar = builder("gfx/packs/menu/menu_slider_bar.png").create();
    menu_plain_field = builder("gfx/packs/menu/menu_plain_field.png").create();
    menu_player_select = builder("gfx/packs/menu/menu_player_select.png").create();
    menu_dialog = builder("gfx/packs/menu/menu_dialog.png").create();
    menu_map_filter = builder("gfx/packs/menu/menu_map_filter.png").create();
    menu_match_select = builder("gfx/packs/menu/menu_match_select.png").create();

    menu_verticalarrows = builder("gfx/packs/menu/menu_vertical_arrows.png").create();

    menu_mode_small = builder("gfx/packs/menu/menu_mode_small.png").create();
    menu_mode_large = builder("gfx/packs/menu/menu_mode_large.png").create();

    spr_dialog = builder("gfx/packs/menu/dialog.png").create();
    spr_dialogbutton = builder("gfx/packs/menu/dialog_button.png").create();
    spr_tournament_background = builder("gfx/packs/menu/tournament_background.png").create();
    spr_tournament_powerup_splash = builder("gfx/packs/menu/tournament_powerup_splash.png").create();
    spr_player_select_background = builder("gfx/packs/menu/player_select_background.png").create();
    spr_player_select_ready = builder("gfx/packs/menu/player_select_ready.png").create();
    {
        //(edited after loading: insetHighlightedPipes)
        const gfxSprite::LoadingGroup none(SpriteGroup::None);
        spr_selectfield = builder("gfx/packs/menu/menu_selectfield.png").create();
        spr_selectfielddisabled = builder("gfx/packs/menu/menu_selectfield_disabled.png").create();
    }
    insetHighlightedPipes(spr_selectfield);
    insetHighlightedPipes(spr_selectfielddisabled);
    //(changed after loading: a load again would lose that)
    spr_selectfield.keepLoaded();
    spr_selectfielddisabled.keepLoaded();
    spr_map_filter_icons = builder("gfx/packs/menu/menu_map_flags.png").create();
    spr_tour_markers = builder("gfx/packs/menu/tour_markers.png").create();
    spr_menu_boxed_numbers = builder("gfx/packs/menu/menu_boxed_numbers.png").create();
    spr_countdown_numbers = builder("gfx/packs/menu/game_countdown_numbers.png").create();
    spr_thumbnail_warps[0] = builder("gfx/packs/menu/menu_warp_preview.png").create();
    spr_thumbnail_warps[1] = builder("gfx/packs/menu/menu_warp_thumbnail.png").create();
    spr_thumbnail_mapitems[0] = builder("gfx/packs/menu/menu_mapitems_preview.png").create();
    spr_thumbnail_mapitems[1] = builder("gfx/packs/menu/menu_mapitems_thumbnail.png").create();

    spr_announcementicons = builder("gfx/packs/menu/menu_announcement_icons.png").create();

    //(the menus' that the matches draw too: kept loaded in matches)
    for (gfxSprite* shared : {&menu_shade, &menu_dialog, &menu_mode_large, &spr_dialog, &spr_countdown_numbers, &spr_announcementicons})
        shared->setGroup(SpriteGroup::Shared);

    spr_platformstarttile = builder("gfx/leveleditor/leveleditor_platformstarttile.png").withAlpha(64).withWrapping().create();
    spr_platformendtile = builder("gfx/leveleditor/leveleditor_selectedtile.png").withAlpha(64).withWrapping().create();
    spr_platformpath = builder("gfx/leveleditor/leveleditor_platform_path.png").withAlpha(128).withWrapping().create();
}

void CResourceManager::loadWorldGraphics()
{
    const fs::path graphicspack = worldgraphicspacklist->currentPath();
    const auto builder = [&graphicspack](std::string_view relpath) {
        return ImageLoader(convertPath(relpath, graphicspack));
    };
    const gfxSprite::LoadingGroup group(SpriteGroup::World, platform::lowMemory());

    spr_worldbackground[1] = builder("gfx/packs/world/preview/world_background.png").create();
    spr_worldforeground[1] = builder("gfx/packs/world/preview/world_foreground.png").create();
    spr_worldforegroundspecial[1] = builder("gfx/packs/world/preview/world_foreground_special.png").create();
    spr_worldpaths[1] = builder("gfx/packs/world/preview/world_paths.png").create();
    freeFullWorldGraphics();    //(the pack's, if it changed)
    if (!platform::lowMemory())
        ensureFullWorldGraphics();

    spr_worldvehicle[0] = builder("gfx/packs/world/world_vehicles.png").create();
    spr_worldvehicle[1] = builder("gfx/packs/world/preview/world_vehicles.png").create();

    spr_worlditems = builder("gfx/packs/world/world_powerups.png").create();
    spr_worlditempopup = builder("gfx/packs/world/world_item_popup.png").create();
    spr_worlditemssmall = builder("gfx/packs/world/world_powerupssmall.png").create();
    spr_worlditemsplace = builder("gfx/packs/world/world_bonusplace.png").create();
    spr_worldbonushouse = builder("gfx/packs/world/world_bonushouse.png").create();
}

void CResourceManager::ensureFullWorldGraphics()
{
    if (spr_worldbackground[0])
        return;
    const fs::path graphicspack = worldgraphicspacklist->currentPath();
    const auto builder = [&graphicspack](std::string_view relpath) {
        return ImageLoader(convertPath(relpath, graphicspack));
    };
    const gfxSprite::LoadingGroup group(SpriteGroup::World);
    spr_worldbackground[0] = builder("gfx/packs/world/world_background.png").create();
    spr_worldforeground[0] = builder("gfx/packs/world/world_foreground.png").create();
    spr_worldforegroundspecial[0] = builder("gfx/packs/world/world_foreground_special.png").create();
    spr_worldpaths[0] = builder("gfx/packs/world/world_paths.png").create();
}

void CResourceManager::freeFullWorldGraphics()
{
    spr_worldbackground[0] = gfxSprite();
    spr_worldforeground[0] = gfxSprite();
    spr_worldforegroundspecial[0] = gfxSprite();
    spr_worldpaths[0] = gfxSprite();
}

void CResourceManager::loadGameGraphics()
{
    std::string graphicspack = gamegraphicspacklist->currentPath().string();

    g_tilesetmanager = new CTilesetManager(graphicspack);

    game_font_small = gfxFont(convertPath("gfx/packs/fonts/font_small.png", graphicspack));
    game_font_large = gfxFont(convertPath("gfx/packs/fonts/font_large.png", graphicspack));

    loadAllSprites();
}

void CResourceManager::loadStartGraphics()
{
    const fs::path graphicspack = menugraphicspacklist->currentPath();
    const auto builder = [&graphicspack](std::string_view relpath) {
        return ImageLoader(convertPath(relpath, graphicspack));
    };

    menu_font_small = gfxFont(convertPath("gfx/packs/menu/menu_font_small.png", graphicspack));
    menu_font_large = gfxFont(convertPath("gfx/packs/menu/menu_font_large.png", graphicspack));

    //load basic stuff
    m_menuBackdropPath = convertPath("gfx/packs/menu/menu_background.png", graphicspack);
    loadMenuBackdrop();
    menu_smw = builder("gfx/packs/menu/menu_smw.png").create();
    menu_version = builder("gfx/packs/menu/menu_version.png").create();
}

namespace {
// A map layer: the screen's format (16 bits on the Xbox; the front one's see-through parts its alpha)
gfxSprite mapLayer()
{
    return gfxSprite::blankScreenFormat(App::screenWidth, App::screenHeight, std::nullopt);
}
} // namespace

void CResourceManager::loadAllGraphics()
{
    loadMenuGraphics();
    loadWorldGraphics();
    loadGameGraphics();

    //The map's layers, drawn over in full before they're shown (predrawbackground, predrawforeground):
    //blank screens, not an image read (and decoded) four times
    //(the screen's format, copied to it as they are. Low memory: the second pair made for a match
    //with animated tiles, useSecondMapLayers)
    for (int k = 0; k < (platform::lowMemory() ? 1 : 2); k++) {
        spr_backmap[k] = mapLayer();
        spr_frontmap[k] = mapLayer();
    }

    //(low memory: loaded for a map with spotlights)
    if (!platform::lowMemory())
        ensureSpotlightOverlay();
}

void CResourceManager::loadMenuBackdrop()
{
    menu_backdrop = ImageLoader(m_menuBackdropPath).withoutColorKey().create();
    //(compact, as the screen: drawn on and copied to it)
    if (SDL_Surface* small = platform::compactSurface(menu_backdrop.getSurface()))
        menu_backdrop = gfxSprite(SdlSurfacePtr(small), std::nullopt);
}

void CResourceManager::ensureMenuBackdrop()
{
    if (menu_backdrop)
        return;
    if (!menu_shade && !menu_shade_black) {
        const gfxSprite::LoadingGroup none(SpriteGroup::None);
        menu_shade = ImageLoader(m_menuShadePath).withAlpha(App::menuTransparency).withChangingAlpha().withoutColorKey().create();
        if (SDL_Surface* small = platform::compactSurface(menu_shade.getSurface()))
            menu_shade = gfxSprite(SdlSurfacePtr(small), std::nullopt);
    }
    loadMenuBackdrop();
    //(shaded once, as the splash screen does)
    SDL_Surface* const previous = blitdest;
    blitdest = menu_backdrop.getSurface();
    drawShade(App::menuTransparency);
    blitdest = previous;
}

void CResourceManager::freeMenuGraphicsForMatch(bool worldMatch)
{
    if (!platform::lowMemory())
        return;
    mapPreviewWaitForLoads();
    //(the menus' backdrop (made again in the menus: ensureMenuBackdrop), and the shade when it's plain
    //black: a match's shading darkens the screen in place then)
    menu_backdrop = gfxSprite();
    if (menu_shade_black)
        menu_shade = gfxSprite();
    gfxSprite::unloadGroup(SpriteGroup::Menu);
    g_tilesetmanager->unloadImages();
    if (!worldMatch) {
        gfxSprite::unloadGroup(SpriteGroup::World);
        freeFullWorldGraphics();
    }
}

void CResourceManager::prepareModeSkins(int gamemode)
{
    if (!platform::lowMemory())
        return;
    const gfxSprite::LoadingGroup none(SpriteGroup::None);    //(full color: as loadAllSprites)
    for (short k = 0; k < MAX_PLAYERS; k++) {
        if (gamemode == game_mode_shyguytag)
            shyguySkin(k);
        else
            spr_shyguy[k] = SpriteStrip();
        if (gamemode == game_mode_chicken)
            chickenSkin(k);
        else
            spr_chocobo[k] = SpriteStrip();
    }
}

SpriteStrip& CResourceManager::shyguySkin(short color)
{
    SpriteStrip& strip = spr_shyguy[static_cast<size_t>(color) & 3];
    if (!strip[0]) {
        const gfxSprite::LoadingGroup none(SpriteGroup::None);
        strip = LoadFullSkin(modeSkinShyguyPath, color);
    }
    return strip;
}

SpriteStrip& CResourceManager::chickenSkin(short color)
{
    SpriteStrip& strip = spr_chocobo[static_cast<size_t>(color) & 3];
    if (!strip[0]) {
        const gfxSprite::LoadingGroup none(SpriteGroup::None);
        strip = LoadFullSkin(modeSkinChickenPath, color);
    }
    return strip;
}

bool CResourceManager::useSecondMapLayers(bool animated)
{
    if (platform::lowMemory() && !animated) {
        spr_backmap[1] = gfxSprite();
        spr_frontmap[1] = gfxSprite();
        return false;
    }
    if (!spr_backmap[1])
        spr_backmap[1] = mapLayer();
    if (!spr_frontmap[1])
        spr_frontmap[1] = mapLayer();
    return true;
}

void CResourceManager::ensureSpotlightOverlay()
{
    //(on the Xbox, loaded only once a map with spotlights is played: 1.2 MB)
    if (!spr_overlay)
        spr_overlay = ImageLoader(convertPath("gfx/packs/menu/menu_shade.png", gamegraphicspacklist->currentPath())).create();
}

bool CResourceManager::LoadGameSounds()
{
    game_values.soundcapable = false;

    if (!sfx_canPlayAudio())
        return false;

    const fs::path soundpack = soundpacklist->currentPath();
    const auto open = [&soundpack](std::string_view relpath) {
        return sfxSound(convertPath(relpath, soundpack));
    };

    sfx_mip = open("sfx/packs/mip.wav");
    sfx_deathsound = open("sfx/packs/death.wav");
    sfx_jump = open("sfx/packs/jump.wav");
    sfx_skid = open("sfx/packs/skid.wav");
    sfx_capejump = open("sfx/packs/capejump.wav");
    sfx_invinciblemusic = open("sfx/packs/invincible.wav");
    sfx_invinciblemusic.setLong(true);
    sfx_extraguysound = open("sfx/packs/1up.wav");
    sfx_sprout = open("sfx/packs/sprout.wav");
    sfx_collectpowerup = open("sfx/packs/collectpowerup.wav");
    sfx_collectfeather = open("sfx/packs/feather.wav");
    sfx_tailspin = open("sfx/packs/tail.wav");
    sfx_storepowerup = open("sfx/packs/storeitem.wav");
    sfx_breakblock = open("sfx/packs/breakblock.wav");
    sfx_bump = open("sfx/packs/bump.wav");
    sfx_coin = open("sfx/packs/coin.wav");
    sfx_fireball = open("sfx/packs/fireball.wav");
    sfx_springjump = open("sfx/packs/springjump.wav");
    sfx_timewarning = open("sfx/packs/timewarning.wav");
    sfx_timewarning.setLong(true);
    sfx_hit = open("sfx/packs/hit.wav");
    sfx_chicken = open("sfx/packs/chicken.wav");
    sfx_transform = open("sfx/packs/transform.wav");
    sfx_yoshi = open("sfx/packs/yoshi.wav");
    sfx_pause = open("sfx/packs/pause.wav");
    sfx_bobombsound = open("sfx/packs/bob-omb.wav");
    sfx_areatag = open("sfx/packs/dcoin.wav");
    sfx_cannon = open("sfx/packs/cannon.wav");
    sfx_burnup = open("sfx/packs/burnup.wav");
    sfx_pipe = open("sfx/packs/warp.wav");
    sfx_thunder = open("sfx/packs/thunder.wav");
    sfx_slowdownmusic = open("sfx/packs/clock.wav");
    sfx_slowdownmusic.setLong(true);
    sfx_flyingsound = open("sfx/packs/slowdown.wav");
    sfx_storedpowerupsound = open("sfx/packs/storedpowerup.wav");
    sfx_kicksound = open("sfx/packs/kick.wav");
    sfx_racesound = open("sfx/packs/race.wav");
    sfx_bulletbillsound = open("sfx/packs/bulletbill.wav");
    sfx_boomerang = open("sfx/packs/boomerang.wav");
    sfx_spit = open("sfx/packs/spit.wav");
    sfx_starwarning = open("sfx/packs/starwarning.wav");
    sfx_powerdown = open("sfx/packs/powerdown.wav");
    sfx_switchpress = open("sfx/packs/switchpress.wav");
    sfx_superspring = open("sfx/packs/superspring.wav");
    sfx_stun = open("sfx/packs/stun.wav");
    sfx_inventory = open("sfx/packs/inventory.wav");
    sfx_worldmove = open("sfx/packs/mapmove.wav");
    sfx_treasurechest = open("sfx/packs/treasurechest.wav");
    sfx_flamecannon = open("sfx/packs/flamecannon.wav");
    sfx_wand = open("sfx/packs/wand.wav");
    sfx_enterstage = open("sfx/packs/enter-stage.wav");
    sfx_gameover = open("sfx/packs/gameover.wav");
    sfx_pickup = open("sfx/packs/pickup.wav");

    game_values.soundcapable = true;
    return true;
}

static bool isAllBlack(const gfxSprite& sprite)
{
    SDL_Surface* surface = sprite.getSurface();
    if (!surface || SDL_BYTESPERPIXEL(surface->format) != 4 || surface->w < 640 || surface->h < 480)
        return false;
    const SDL_PixelFormatDetails* details = SDL_GetPixelFormatDetails(surface->format);
    const Uint32 alphaMask = details ? details->Amask : 0;
    const Uint32 black = SDL_MapSurfaceRGB(surface, 0, 0, 0) & ~alphaMask;
    if (!SDL_LockSurface(surface))
        return false;
    bool all = true;
    for (int y = 0; y < surface->h && all; y++) {
        const Uint32* row = reinterpret_cast<const Uint32*>(static_cast<const Uint8*>(surface->pixels) + static_cast<ptrdiff_t>(y) * surface->pitch);
        for (int x = 0; x < surface->w && all; x++)
            all = (row[x] & ~alphaMask) == black && (row[x] & alphaMask) == alphaMask;
    }
    SDL_UnlockSurface(surface);
    return all;
}

void CResourceManager::drawShade(Uint8 alpha)
{
    if (menu_shade_black && blitdest && gfx_darken(blitdest, alpha))
        return;
    menu_shade.setalpha(alpha);
    menu_shade.draw(0, 0);
}
