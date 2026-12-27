@{
    Description = "Djoko 2026 (a la derecha de Djoko Prime) contra Djoko Prime: grilla, cara a cara y entrada al partido"
    Xbe         = "TopSpin(Menu).xbe"
    Input       = @{ MENU = "@zz_djoko26.txt"; MENU_P2 = "@zz_djoko26_p2.txt"; GAME = "@bot_scenes.txt"; GAME_P2 = "@bot_game_p2.txt" }
    Env         = @{ TOPSPIN_PADS = "2" }
    End         = "Menu@2:300"
    TimeoutSec  = 85
    ShotEvery   = 40
}
