--TEST--
Stress: Fhreads\Atomic: no lost update with add() and compareAndSet()
--FILE--
<?php
class T extends Thread {
    public function __construct(public $sum, public $max, public $turns, public $id) {}
    public function run() {
        $sum = $this->sum; $max = $this->max; $id = $this->id;
        for ($i = 0; $i < 20000; $i++) {
            $sum->add($i % 3 - 1 + $id);
            do { $x = $max->get(); } while (!$max->compareAndSet($x, $x + 2));
        }
        /* set() publishes what was written before */
        while ($this->turns['turn']->get() !== $id);
        $this->turns['text'] .= $id;
        $this->turns['turn']->set($id + 1);
    }
}
$sum = new Fhreads\Atomic;
$max = new Fhreads\Atomic;
$turns = new Threaded;
$turns['turn'] = new Fhreads\Atomic;
$turns['text'] = '';
for ($i = 0; $i < 8; $i++) ($threads[] = new T($sum, $max, $turns, $i))->start();
foreach ($threads as $t) $t->join();
$expected = 0;
for ($i = 0; $i < 20000; $i++) $expected += 8 * ($i % 3 - 1) + 28;
var_dump($sum->get() === $expected, $max->get(), $turns['text']);
?>
--EXPECT--
bool(true)
int(320000)
string(8) "01234567"
