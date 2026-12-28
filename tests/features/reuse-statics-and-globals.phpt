--TEST--
Nothing of a finished thread is visible in the next one: statics, globals, symbols
--FILE--
<?php
class State {
    public static $counter = 0;
    public static function next() {
        static $n = 0;
        return ++$n;
    }
}
function next_value() {
    static $n = 0;
    return ++$n;
}

class T extends Thread {
    public $result;

    public function run() {
        $GLOBALS['leak'] ??= 0;
        $this->result = [
            ++State::$counter, State::next(), next_value(), ++$GLOBALS['leak'],
            defined('LEAKED'), function_exists('leaked'), class_exists('Leaked', false),
            count(spl_autoload_functions()), isset($_SERVER['leak']), error_get_last(),
        ];
        define('LEAKED', 1);
        eval('function leaked() {} class Leaked {}');
        spl_autoload_register(function () {});
        $_SERVER['leak'] = 1;
        @trigger_error('leak');
    }
}
for ($i = 0; $i < 5; $i++) {
    $t = new T;
    $t->start();
    $t->join();
    echo json_encode($t->result), "\n";
}
var_dump(State::$counter, State::next(), next_value(), isset($GLOBALS['leak']), defined('LEAKED'), class_exists('Leaked', false));
?>
--EXPECT--
[1,1,1,1,false,false,false,0,false,null]
[1,1,1,1,false,false,false,0,false,null]
[1,1,1,1,false,false,false,0,false,null]
[1,1,1,1,false,false,false,0,false,null]
[1,1,1,1,false,false,false,0,false,null]
int(0)
int(1)
int(1)
bool(false)
bool(false)
bool(false)
