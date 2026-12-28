# Screen shake

`ScreenShake::FixInit` (TMS113 and TMS121) clears the shake members of `CAnimationDisplayer` after its constructor, because the client never initializes them. Without it the camera sometimes jumps between the edges of the map from login until the client is closed.
