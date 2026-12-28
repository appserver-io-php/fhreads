--TEST--
PTHREADS_INHERIT_NONE: only what the thread class needs
--FILE--
<?php
const USER_CONSTANT = 1;
function user_function() {}
class Unrelated {}
interface Marker { const M = 'marker'; }
trait Helper { public function help() { return 'helped'; } }
abstract class Base extends Thread implements Marker {
    use Helper;
    protected static $static = 'static';
}
class T extends Base {
    public $member = ['m'];
    public function run() {
        var_dump(defined('USER_CONSTANT'), function_exists('user_function'), class_exists('Unrelated', false));
        var_dump(ini_get('user_agent'));
        var_dump($this->help(), self::M, self::$static, $this->member, $this instanceof Marker);
    }
}
ini_set('user_agent', 'changed');
$t = new T;
$t->start(PTHREADS_INHERIT_NONE);
$t->join();
?>
--EXPECTF--
bool(false)
bool(false)
bool(false)
string(0) ""
string(6) "helped"
string(6) "marker"
string(6) "static"
array(1) {
  [0]=>
  string(1) "m"
}
bool(true)
