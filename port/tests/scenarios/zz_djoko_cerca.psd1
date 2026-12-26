@{
    Description = "Djokovic (P1) vs Nadal en Paris, directo al partido y dejando correr las escenas (primeros planos)"
    Xbe         = "TopSpin(Game).xbe"
    LaunchData  = "launchdata_djoko.bin"
    Input       = @{ GAME = "@bot_scenes.txt" }
    Env         = @{ TOPSPIN_PADS = "2" }
    TimeoutSec  = 58
    ShotEvery   = 15
}
