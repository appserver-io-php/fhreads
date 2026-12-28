--TEST--
Static array with a resource per thread
--FILE--
<?php
class file {
    public static $fps;

    public static function __callStatic($method, $args) {
        $tid = Thread::getCurrentThreadId();
        if (!isset(self::$fps[$tid])) {
            self::$fps[$tid] = fopen(__FILE__, "r");
        }
        return call_user_func_array(array("file", "_{$method}"), array_merge($args, array($tid)));
    }

    public static function _get($arg, $tid) {
        printf("%s: %s\n", __METHOD__, $arg);
        var_dump(self::$fps[$tid]);
    }
}

class UserThread extends Thread {
    public function run() {
        $i = 2;
        file::get("something" . (++$i));
        file::get("something" . (++$i));
    }
}

$i = 0;
file::get("something" . (++$i));
file::get("something" . (++$i));

$thread = new UserThread();
$thread->start();
$thread->join();

/* our own resource is untouched */
var_dump(fread(file::$fps[Thread::getCurrentThreadId()], 5));
?>
--EXPECTF--
file::_get: something1
resource(%d) of type (stream)
file::_get: something2
resource(%d) of type (stream)
file::_get: something3
resource(%d) of type (stream)
file::_get: something4
resource(%d) of type (stream)
string(5) "<?php"
