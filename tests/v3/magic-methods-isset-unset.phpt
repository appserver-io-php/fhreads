--TEST--
__isset and __unset
--FILE--
<?php
class Test extends Threaded {
    public function __isset($key) {
        printf("magic %s %s\n", __FUNCTION__, $key);
        return isset($this[$key]);
    }

    public function __unset($key) {
        printf("magic %s %s\n", __FUNCTION__, $key);
        unset($this[$key]);
    }
}
$test = new Test();
$test->one = 1;
/* exists, so no interceptor is involved */
var_dump(isset($test->one));
unset($test->one);
var_dump(isset($test->one));
unset($test->one);
?>
--EXPECT--
bool(true)
magic __isset one
bool(false)
magic __unset one
