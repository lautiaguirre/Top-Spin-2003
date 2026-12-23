@{
    Description = "Del Potro (launchdata directo Gambill vs Sampras): log de escala por draw"
    Xbe         = "TopSpin(Game).xbe"
    LaunchData  = "launchdata_delpotro.bin"
    Input       = @{ GAME = "@bot_game.txt"; GAME_P2 = "@bot_game_p2.txt" }
    Env         = @{ TOPSPIN_PADS = "2"; TOPSPIN_PLAYERSCALE = "1.3" }
    TimeoutSec  = 100
    ShotEvery   = 15
}
