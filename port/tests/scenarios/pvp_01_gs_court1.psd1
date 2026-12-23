@{
    Description = "PvP hombres singles, Grand Slam cancha 1 (Melbourne), 2 games 1 set -> resultado -> Menu"
    Input       = @{ MENU = "@menu_pvp_01_gs_court1.txt"; MENU_P2 = "@menu_pvp_01_gs_court1_p2.txt"; GAME = "@bot_game.txt"; GAME_P2 = "@bot_game_p2.txt"; MENU2 = "@menu_after_match.txt" }
    Env         = @{ TOPSPIN_PADS = "2" }
    End         = "Menu@2:1500"
    TimeoutSec  = 900
    ShotEvery   = 600
}
