@{
    Description = "Partido PvP con JM. Del Potro (ex Gambill) para ver su nombre en el marcador"
    Xbe         = "TopSpin(Menu).xbe"
    Input       = @{ MENU = "@zz_delpotro.txt"; MENU_P2 = "@zz_delpotro_p2.txt"; GAME = "@bot_game.txt"; GAME_P2 = "@bot_game_p2.txt" }
    Env         = @{ TOPSPIN_PADS = "2" }
    End         = "Menu@2:1500"
    TimeoutSec  = 150
    ShotEvery   = 120
}
