@{
    Description = "Diagnostico del marcador (HUD): PvP directo con trazas de E/S y texturas"
    Xbe         = "TopSpin(Game).xbe"
    LaunchData  = "launchdata_pvp.bin"
    Input       = @{ GAME = "@bot_game.txt"; GAME_P2 = "@bot_game_p2.txt" }
    Env         = @{ TOPSPIN_PADS = "2"; TOPSPIN_AUDIOSTATS = "1" }
    End         = "Menu@1:1500"
    TimeoutSec  = 60
    ShotEvery   = 300
}
