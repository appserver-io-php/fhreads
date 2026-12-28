--TEST--
Tasks that the worker has already taken over can be counted and removed, and are released after a kill()
--FILE--
<?php
class Hold extends Threaded {
    public $running = false, $go = false;
    public function run() {
        $this->synchronized(function () {
            $this->running = true;
            $this->notify();
            while (!$this->go) $this->wait();
        });
    }
    public function await() { $this->synchronized(function () { while (!$this->running) $this->wait(); }); }
    public function release() { $this->synchronized(function () { $this->go = true; $this->notify(); }); }
}
class Task extends Threaded {
    public $done = 0;
    public function __construct(public $n) {}
    public function run() { $this->done++; }
}
class Loud extends Task { public function __destruct() { echo "task $this->n released\n"; } }

/* The worker takes over what is there when it looks: the first two in one step, as it is
 * busy with $first when they come. */
$w = new Worker;
$w->start();
$w->stack($first = new Hold);
$first->await();
$w->stack($hold = new Hold);
$tasks = [];
for ($i = 0; $i < 4; $i++) $tasks[] = new Task($i);
var_dump($w->stack($tasks[0]), $w->stack($tasks[1]));
$first->release();
$hold->await(); /* tasks 0 and 1 are taken over by now */
var_dump($w->getStacked());
var_dump($w->stack($tasks[2]), $w->stack($tasks[1]), $w->stack($tasks[3]));
var_dump($w->unstack($tasks[1])); /* only the first one */
var_dump($w->unstack($tasks[2]));
$hold->release();
$w->shutdown();
foreach ($tasks as $t) echo $t->n, ': ', $t->done, "\n";

/* everything at once */
$w = new Worker;
$w->start();
$w->stack($first = new Hold);
$first->await();
$w->stack($hold = new Hold);
$w->stack($a = new Task('a'));
$first->release();
$hold->await();
$w->stack($b = new Task('b'));
var_dump($w->unstack(), $w->getStacked());
$hold->release();
$w->shutdown();
var_dump($a->done, $b->done);

/* never executed */
$w = new Worker;
$w->start();
$w->stack($first = new Hold);
$first->await();
$w->stack($hold = new Hold);
$w->stack(new Loud('c'));
$first->release();
$hold->await();
$w->stack(new Loud('d'));
$w->kill();
$w->join();
echo "joined\n";
unset($w, $first, $hold); /* these two know their worker */
echo "end\n";
?>
--EXPECT--
int(2)
int(3)
int(2)
int(3)
int(4)
int(5)
int(4)
int(3)
0: 1
1: 1
2: 0
3: 1
int(0)
int(0)
int(0)
int(0)
joined
task c released
task d released
end
