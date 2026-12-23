@{
    Description = "Diagnóstico: partido directo, volcado de los draws de un frame (TOPSPIN_DUMPFRAME)"
    Xbe         = "TopSpin(Game).xbe"
    LaunchData  = "launchdata_pvp.bin"
    Input       = @{ GAME = "@bot_game.txt"; GAME_P2 = "@bot_game_p2.txt" }
    Env         = @{ TOPSPIN_PADS = "2"; TOPSPIN_DUMPFRAME = "2400"; TOPSPIN_SHOTRANGE = "2400-2400/1" }
    TimeoutSec  = 75
    ShotEvery   = 0
}
