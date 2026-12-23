@{
    Description = "Nadal (P1) vs Federer en Paris, directo al partido y dejando correr las escenas (primeros planos)"
    Xbe         = "TopSpin(Game).xbe"
    LaunchData  = "launchdata_nadal.bin"
    Input       = @{ GAME = "@bot_scenes.txt" }
    Env         = @{ TOPSPIN_PADS = "2" }
    TimeoutSec  = 70
    ShotEvery   = 15
}
