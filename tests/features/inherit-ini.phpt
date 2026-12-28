--TEST--
PTHREADS_INHERIT_INI
--FILE--
<?php
class T extends Thread {
    public function run() {
        echo json_encode([ini_get('user_agent'), ini_get('precision')]), "\n";
        ini_set('user_agent', 'child');
    }
}
$default = ini_get('precision');
ini_set('user_agent', 'parent');
ini_set('precision', '5');
foreach ([PTHREADS_INHERIT_INI, PTHREADS_INHERIT_ALL, PTHREADS_INHERIT_ALL & ~PTHREADS_INHERIT_INI] as $options) {
    $t = new T;
    $t->start($options);
    $t->join();
}
var_dump(ini_get('user_agent'), $default);
?>
--INI--
precision=14
--EXPECT--
["parent","5"]
["parent","5"]
["","14"]
string(6) "parent"
string(2) "14"
