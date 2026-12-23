@{
    Description = "Exhibicion directa (Game.xbe + launchdata_exhibition.bin: Melbourne, singles) hasta volver al Menu"
    Xbe         = "TopSpin(Game).xbe"
    LaunchData  = "launchdata_exhibition.bin"
    Input       = @{ GAME = "@bot_game.txt"; MENU = "@menu_after_match.txt" }
    End         = "Menu@1:1500"
    TimeoutSec  = 1500
    ShotEvery   = 1200
}
