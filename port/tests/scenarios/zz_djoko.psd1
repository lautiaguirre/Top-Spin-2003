@{
    Description = "Grilla con Djokovic (a la derecha de Nadal), eleccion Djokovic vs Blake (abajo a la izquierda) y entrada al partido"
    Xbe         = "TopSpin(Menu).xbe"
    Input       = @{ MENU = "@zz_djoko.txt"; MENU_P2 = "@zz_djoko_p2.txt"; GAME = "@bot_scenes.txt"; GAME_P2 = "@bot_game_p2.txt" }
    Env         = @{ TOPSPIN_PADS = "2" }
    End         = "Menu@2:300"
    TimeoutSec  = 85
    ShotEvery   = 40
}
