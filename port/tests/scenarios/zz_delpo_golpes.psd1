@{
    Description = "Del Potro (P1) con su modelo, altura y golpes propios, directo al partido"
    Xbe         = "TopSpin(Game).xbe"
    LaunchData  = "launchdata_delpotro.bin"
    Input       = @{ GAME = "@bot_djoko.txt"; GAME_P2 = "@bot_game.txt" }
    Env         = @{ TOPSPIN_PADS = "2"; TOPSPIN_SHOTLOG = "1" }
    TimeoutSec  = 58
    ShotEvery   = 10
}
