--TEST--
Autoloading inside a thread
--FILE--
<?php
class T extends Thread {
    public $log;
    public $object;

    public function run() {
        $log = $this->log;
        spl_autoload_register(static function ($class) use ($log) {
            $log[] = $class;
            match ($class) {
                'App\Model' => eval('namespace App; class Model extends Base { const C = Other::X; }'),
                'App\Base' => eval('namespace App; abstract class Base extends \Threaded implements Contract { public function name() { return static::class; } }'),
                'App\Contract' => eval('namespace App; interface Contract {}'),
                'App\Other' => eval('namespace App; class Other { const X = "other"; }'),
                default => null,
            };
        });
        $this->object = new App\Model;
        var_dump($this->object->name(), App\Model::C, class_exists('Unknown'));
    }
}
$t = new T;
$t->log = new Threaded;
$t->start();
$t->join();
echo implode(' ', iterator_to_array($t->log)), "\n";
/* the class is known here because the object is */
var_dump($t->object->name(), $t->object instanceof App\Contract);
?>
--EXPECT--
string(9) "App\Model"
string(5) "other"
bool(false)
App\Model App\Base App\Contract App\Other Unknown
string(9) "App\Model"
bool(true)
