--TEST--
Mutex operations
--FILE--
<?php
$mutex = Mutex::create();
var_dump(is_int($mutex));
var_dump(Mutex::lock($mutex));
var_dump(Mutex::unlock($mutex));
var_dump(Mutex::destroy($mutex));
?>
--EXPECT--
bool(true)
bool(true)
bool(true)
bool(true)
