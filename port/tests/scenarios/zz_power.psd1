@{
    Description = "Golpes de potencia: PvP directo (Game.xbe + launchdata_pvp.bin: 2 controles, Melbourne) hasta volver al Menu"
    Xbe         = "TopSpin(Game).xbe"
    LaunchData  = "launchdata_pvp.bin"
    Input       = @{ GAME = "@bot_power.txt"; GAME_P2 = "@bot_game_p2.txt"; MENU = "@menu_after_match.txt" }
    Env         = @{ TOPSPIN_PADS = "2" }
    End         = "Menu@1:1500"
    TimeoutSec  = 1500
    ShotEvery   = 600
}
