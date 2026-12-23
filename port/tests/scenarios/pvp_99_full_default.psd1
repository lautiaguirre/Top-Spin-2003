@{
    Description = "PvP partido completo por defecto (3 games x 3 sets, Melbourne) -> resultado -> Menu"
    Input       = @{ MENU = "@menu_pvp_99_full_default.txt"; MENU_P2 = "@menu_pvp_99_full_default_p2.txt"; GAME = "@bot_game.txt"; GAME_P2 = "@bot_game_p2.txt"; MENU2 = "@menu_after_match.txt" }
    Env         = @{ TOPSPIN_PADS = "2" }
    End         = "Menu@2:1500"
    TimeoutSec  = 2400
    ShotEvery   = 600
}
