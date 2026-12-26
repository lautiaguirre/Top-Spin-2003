@{
    Description = "Djokovic (P1) vs Nadal en Paris: todos los botones, con registro de cada tiro y donde pica (TOPSPIN_SHOTLOG)"
    Xbe         = "TopSpin(Game).xbe"
    LaunchData  = "launchdata_djoko.bin"
    Input       = @{ GAME = "@bot_djoko.txt"; GAME_P2 = "@bot_game.txt" }
    Env         = @{ TOPSPIN_PADS = "2"; TOPSPIN_SHOTLOG = "1" }
    TimeoutSec  = 58
    ShotEvery   = 60
}
