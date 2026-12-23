@{
    Description = "Arranque normal por default.xbe: intro (overlay), START la saltea, llega al Menu"
    Xbe         = "default.xbe"
    Input       = @{ DEFAULT = "6000:START,7000:A,9000:START,11000:START" }
    End         = "Menu@1:600"
    TimeoutSec  = 150
    ShotEvery   = 240
}
