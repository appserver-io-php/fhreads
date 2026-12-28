--TEST--
Every thread is told about a deprecated class constant, whatever others do meanwhile
--FILE--
<?php
class Old {
    #[Deprecated('use another one')]
    const X = 1;
}

class T extends Thread {
    public $seen = 0;

    public function __construct(public $name, public $sync) {}

    public function run() {
        set_error_handler(function () {
            $this->seen = $this->seen + 1;
            if ($this->name == 'first') {
                /* Stay in the handler until the other one has used the constant. */
                $this->sync->in = 1;
                while (!$this->sync->out) usleep(100);
                if ($this->sync->fatal) {
                    ini_set('display_errors', 0);
                    str_repeat('x', PHP_INT_MAX >> 2);
                }
            }
            return true;
        });
        if ($this->name == 'second') {
            while (!$this->sync->in) usleep(100);
        }
        $x = Old::X;
        if ($this->name == 'second') $this->sync->out = 1;
    }
}

foreach ([0, 1] as $fatal) {
    $sync = new Threaded;
    $sync->in = $sync->out = 0;
    $sync->fatal = $fatal;
    $a = new T('first', $sync);
    $b = new T('second', $sync);
    $a->start();
    $b->start();
    $a->join();
    $b->join();
    echo $a->seen, ' ', $b->seen, "\n";
}
$c = new T('later', $sync);
$c->start();
$c->join();
echo $c->seen, "\n";
?>
--EXPECT--
1 1
1 1
1
