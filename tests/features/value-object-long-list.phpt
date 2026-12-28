--TEST--
A long linked list of plain objects
--FILE--
<?php
class Item {
    public $next = null;
    public function __construct(public int $n) {}
}

/* sanitizers need several times the stack per level */
$length = in_array(getenv('FH_VARIANT'), ['asan', 'tsan']) ? 300 : 5000;
$head = null;
for ($i = 0; $i < $length; $i++) {
    $item = new Item($i);
    $item->next = $head;
    $head = $item;
}

$t = new class extends Thread {
    public $list;
    public $sum;

    public function run() {
        $sum = 0;
        for ($item = $this->list; $item; $item = $item->next) {
            $sum += $item->n;
        }
        $this->sum = $sum;
    }
};
$t->list = $head;
$t->start();
$t->join();
var_dump($t->sum === array_sum(range(0, $length - 1)));
?>
--EXPECT--
bool(true)
