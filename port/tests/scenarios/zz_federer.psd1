@{
    Description = "Partido corto Federer (slot de Grosjean) vs Grosjean (slot de Chang)"
    Xbe         = "TopSpin(Menu).xbe"
    Input       = @{ MENU = "@zz_federer.txt"; MENU_P2 = "@zz_federer_p2.txt"; GAME = "@bot_game.txt"; GAME_P2 = "@bot_game_p2.txt" }
    Env         = @{ TOPSPIN_PADS = "2" }
    End         = "Menu@2:1500"
    TimeoutSec  = 150
    ShotEvery   = 120
}
