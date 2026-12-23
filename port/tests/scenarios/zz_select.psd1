@{
    Description = "Diagnostico PLAYER SELECT: recorre jugadores (pad 1) para ver el personaje preseleccionado"
    Xbe         = "TopSpin(Menu).xbe"
    Input       = @{ MENU = "@zz_select.txt"; MENU_P2 = "@zz_select_p2.txt" }
    Env         = @{ TOPSPIN_PADS = "2" }
    End         = "Menu@2:1500"
    TimeoutSec  = 80
    ShotEvery   = 60
}
