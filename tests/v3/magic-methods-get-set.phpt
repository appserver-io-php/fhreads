--TEST--
__set stores the member through the offset
--FILE--
<?php
class Test extends Threaded {
    public function __get($key) {
        printf("magic %s %s\n", __FUNCTION__, $key);
        return null;
    }

    public function __set($key, $value) {
        printf("magic %s %s\n", __FUNCTION__, $key);
        $this[$key] = $value;
    }
}

$test = new Test();
var_dump($test->one);
$test->one = "one";
/* exists now, so no interceptor is involved */
var_dump($test->one);
$test->one = "two";
var_dump($test->one);
?>
--EXPECT--
magic __get one
NULL
magic __set one
string(3) "one"
string(3) "two"
