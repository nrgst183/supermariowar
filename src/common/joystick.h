#pragma once

#include <SDL3/SDL.h>

#include <array>
#include <map>
#include <string>
#include <vector>

class JoystickManager {
public:
    static JoystickManager& instance();

    void init();
    void shutdown();

    void handleEvent(const SDL_Event& event);

    const std::map<SDL_JoystickID, SDL_Joystick*>& openedDevices() const { return m_opened; }

    std::string nameFor(SDL_JoystickID deviceId) const;
    SDL_Joystick* handleFor(SDL_JoystickID deviceId);

    std::vector<SDL_JoystickID> instanceIdsForGuid(const SDL_GUID& guid) const;

    // A player's controller gone during a match: true from when a controller the player was seen
    // playing with is unplugged until they have one again (plugged back in: on a PC the same kind of
    // controller, or any, is given back to them; on the Xbox, into their port). Players on the
    // keyboard never miss one.
    bool padMissing(short player);
    // A match starts: only controllers connected from now on count
    void watchPads();

private:
    JoystickManager() = default;
    JoystickManager(const JoystickManager&) = delete;
    JoystickManager& operator=(const JoystickManager&) = delete;

    void scan();
    bool open(SDL_JoystickID deviceId);
    void close(SDL_JoystickID deviceId);
    void releasePlayersUsingDevice(SDL_JoystickID deviceId, const SDL_GUID& guid);
    void giveBackLostPad(SDL_JoystickID deviceId);
    bool padConnected(short player) const;

    std::map<SDL_JoystickID, SDL_Joystick*> m_opened;
    std::array<bool, 4> m_watched {};    // a controller of theirs seen connected in this match
    std::array<bool, 4> m_lost {};       // their controller was unplugged (a PC: they're on the keyboard now)
    std::array<SDL_GUID, 4> m_lostGuid {};
};
