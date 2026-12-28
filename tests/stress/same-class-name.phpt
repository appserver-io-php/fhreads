--TEST--
Stress: every thread declares its own version of the same class
--FILE--
<?php
class T extends Thread {
    public $id;
    public $result;
    public function __construct($id) { $this->id = $id; }
    public function run() {
        eval("class Same { public \$p{$this->id} = {$this->id}; const C = {$this->id}; static \$s = {$this->id};
            public function get() { static \$n = 0; return [\$this->p{$this->id}, self::C, self::\$s, ++\$n]; } }");
        $sum = 0;
        for ($i = 0; $i < 200; $i++) {
            $sum += array_sum((new Same)->get());
        }
        $this->result = $sum;
    }
}
$bad = 0;
for ($round = 0; $round < 20; $round++) {
    $threads = [];
    for ($i = 0; $i < 16; $i++) {
        $threads[$i] = new T($i);
        $threads[$i]->start();
    }
    foreach ($threads as $i => $thread) {
        $thread->join();
        if ($thread->result !== 200 * 3 * $i + 20100) $bad++;
    }
}
var_dump($bad, class_exists('Same', false));
?>
--EXPECT--
int(0)
bool(false)
