@{
    Description = "Saque fuerte (RT+A) y golpes potentes; capturas automaticas al aparecer la estela / efecto de potencia"
    Xbe         = "TopSpin(Game).xbe"
    LaunchData  = "launchdata_pvp.bin"
    Input       = @{ GAME = "@bot_power.txt"; GAME_P2 = "@bot_power.txt" }
    Env         = @{ TOPSPIN_PADS = "2"; TOPSPIN_FXSHOTS = "3"; TOPSPIN_POWERDUMP = "1" }
    End         = "Menu@1:1500"
    TimeoutSec  = 300
    ShotEvery   = 100000
}
