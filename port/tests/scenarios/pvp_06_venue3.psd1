@{
    Description = "PvP hombres singles, tipo de sede 3 cancha 1, 2 games 1 set -> resultado -> Menu"
    Input       = @{ MENU = "@menu_pvp_06_venue3.txt"; MENU_P2 = "@menu_pvp_06_venue3_p2.txt"; GAME = "@bot_game.txt"; GAME_P2 = "@bot_game_p2.txt"; MENU2 = "@menu_after_match.txt" }
    Env         = @{ TOPSPIN_PADS = "2" }
    End         = "Menu@2:1500"
    TimeoutSec  = 900
    ShotEvery   = 600
}
