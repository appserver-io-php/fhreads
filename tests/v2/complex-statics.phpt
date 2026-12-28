--TEST--
Static array with an object per thread (bug #32)
--FILE--
<?php
class sql {
    public static $connection;

    public static function __callStatic($method, $args) {
        $tid = Thread::getCurrentThreadId();
        if (!isset(self::$connection[$tid])) {
            self::$connection[$tid] = new sql();
        }
        return call_user_func_array(array(self::$connection[$tid], "_{$method}"), $args);
    }

    public function _query($sql) {
        printf("%s: %s\n", __METHOD__, $sql);
    }
}

class UserThread extends Thread {
    public function run() {
        sql::query("SELECT * FROM mysql.user");
        sql::query("SELECT * FROM mysql.user");
    }
}

sql::query("SELECT * FROM mysql.user");
sql::query("SELECT * FROM mysql.user");

$thread = new UserThread();
$thread->start();
$thread->join();

var_dump(count(sql::$connection));
?>
--EXPECT--
sql::_query: SELECT * FROM mysql.user
sql::_query: SELECT * FROM mysql.user
sql::_query: SELECT * FROM mysql.user
sql::_query: SELECT * FROM mysql.user
int(1)
