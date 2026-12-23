@{
    Description = "PvP hombres singles, Grand Slam cancha 1 (Melbourne), 2 games 1 set -> resultado -> Menu"
    Input       = @{ MENU = "@zz_v_menu.txt"; GAME = "@bot_game.txt"; GAME_P2 = "@bot_game_p2.txt"; MENU2 = "@menu_after_match.txt" }
    Env         = @{ TOPSPIN_PADS = "2" }
    End         = "Menu@1:1500"
    TimeoutSec  = 60
    ShotEvery   = 5000
}
