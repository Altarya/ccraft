print("This is a test")
ffi.C.testPrint(ffi.cast("char *", "This is test 2"))