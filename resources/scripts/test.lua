print("This is a test")
C.testPrint(Ccast("char *", "This is test 2"))

function LoadGame()
    C.gameSceneList[C.MAIN_MENU].unload()
    C.gameSceneList[C.LOADING].load()
end