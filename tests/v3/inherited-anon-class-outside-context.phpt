--TEST--
Anonymous thread created in a thread and used by the main thread (#505)
--FILE--
<?php
class Test extends Thread {
    public $alive = true;
    public $anonymous;

    /**
     * doccomment run
     */
    public function run() {
        /**
         * doccomment anonymous
         */
        $anonymous = new class extends Thread {
            const CONSTANT = 'constant';
            /**
             * @var
             */
            public $pubProp;
            protected $protProp;
            private $privProp;
            public static $staticProp;
            public $ready;
            public function run() {
                var_dump('anonymous run');
                $this->ready = true;
            }
            public function method() {
                var_dump('method executed', self::CONSTANT);
            }
            public static function staticMethod() {}
        };
        $anonymous->start();
        $anonymous->join();
        $this->synchronized(function () use ($anonymous) {
            $this->anonymous = $anonymous;
            $this->notify();
            while ($this->alive) {
                $this->wait();
            }
        });
    }
}
$test = new Test();
$test->start();
$test->synchronized(function () use ($test) {
    while (!isset($test->anonymous)) {
        $test->wait();
    }
    var_dump($test->anonymous->ready, count($test->anonymous));
    $test->anonymous->run();
    $test->anonymous->method();
    $test->alive = false;
    $test->notify();
});
$test->join();
?>
--EXPECT--
string(13) "anonymous run"
bool(true)
int(4)
string(13) "anonymous run"
string(15) "method executed"
string(8) "constant"
