@{
    Description = "Partido corto Nadal (slot 6, a la derecha de Kuerten) vs Federer"
    Xbe         = "TopSpin(Menu).xbe"
    Input       = @{ MENU = "@zz_nadal.txt"; MENU_P2 = "@zz_nadal_p2.txt"; GAME = "@bot_drive.txt"; GAME_P2 = "@bot_game_p2.txt" }
    Env         = @{ TOPSPIN_PADS = "2" }
    End         = "Menu@2:1500"
    TimeoutSec  = 150
    ShotEvery   = 90
}
