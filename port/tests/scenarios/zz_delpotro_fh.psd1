@{
    Description = "Del Potro: forehand a una mano y altura (escala exagerada 1.3 solo en esta prueba)"
    Xbe         = "TopSpin(Menu).xbe"
    Input       = @{ MENU = "@zz_delpotro.txt"; MENU_P2 = "@zz_delpotro_p2.txt"; GAME = "@bot_game.txt"; GAME_P2 = "@bot_game_p2.txt" }
    Env         = @{ TOPSPIN_PADS = "2"; TOPSPIN_PLAYERSCALE = "1.3" }
    TimeoutSec  = 130
    ShotEvery   = 15
}
