--TEST--
Stress: threads declare classes and exchange their objects
--FILE--
<?php
class T extends Thread {
    public $store;
    public $id;
    public $bad;
    public function __construct($store, $id) {
        $this->store = $store;
        $this->id = $id;
    }
    public function run() {
        spl_autoload_register(function ($class) {
            if (preg_match('/^(Base|Child)_(\d+)_(\d+)$/', $class, $m)) {
                eval($m[1] === 'Base'
                    ? "abstract class $class extends Threaded { const N = $m[3]; public \$tag = '$m[2]'; abstract function id(); }"
                    : "class $class extends Base_$m[2]_$m[3] { public function id() { return \$this->tag . '/' . self::N; } }");
            }
        });
        $bad = 0;
        for ($i = 0; $i < 40; $i++) {
            $class = "Child_{$this->id}_$i";
            $this->store["{$this->id}/$i"] = new $class;
            /* whatever the others have stored so far */
            foreach ($this->store as $key => $object) {
                if ($object->id() !== $key) $bad++;
                if (mt_rand(0, 3) === 0) break;
            }
        }
        $this->bad = $bad;
    }
}
$store = new Threaded;
$threads = [];
for ($i = 0; $i < 12; $i++) {
    $threads[$i] = new T($store, $i);
    $threads[$i]->start();
}
$bad = 0;
foreach ($threads as $thread) {
    $thread->join();
    $bad += $thread->bad;
}
foreach ($store as $key => $object) {
    if ($object->id() !== $key) $bad++;
}
var_dump($bad, count($store));
?>
--EXPECT--
int(0)
int(480)
