--TEST--
Pool with a worker class, constructor arguments and collect()
--FILE--
<?php
class WebWorker extends Worker {
    public $logger;

    public function __construct(SafeLog $logger) {
        $this->logger = $logger;
    }
}

class WebWork extends Threaded {
    protected $complete;

    public function isComplete() {
        return $this->complete;
    }

    public function run() {
        $this->worker->logger->log("%s executing in Thread #%u",
            __CLASS__, $this->worker->getThreadId());
        $this->complete = true;
    }
}

class SafeLog extends Threaded {
    public function log($message, ...$args) {
        $this->synchronized(function () use ($message, $args) {
            echo vsprintf("{$message}\n", $args);
        });
    }
}

$pool = new Pool(8, 'WebWorker', array(new SafeLog()));

for ($i = 0; $i < 14; $i++) {
    $pool->submit(new WebWork());
}
$pool->shutdown();

$pool->collect(function ($work) {
    return $work->isComplete();
});

var_dump($pool);
?>
--EXPECTF--
WebWork executing in Thread #%d
WebWork executing in Thread #%d
WebWork executing in Thread #%d
WebWork executing in Thread #%d
WebWork executing in Thread #%d
WebWork executing in Thread #%d
WebWork executing in Thread #%d
WebWork executing in Thread #%d
WebWork executing in Thread #%d
WebWork executing in Thread #%d
WebWork executing in Thread #%d
WebWork executing in Thread #%d
WebWork executing in Thread #%d
WebWork executing in Thread #%d
object(Pool)#%d (6) {
  ["size":protected]=>
  int(8)
  ["class":protected]=>
  string(9) "WebWorker"
  ["workers":protected]=>
  array(0) {
  }
  ["work":protected]=>
  array(0) {
  }
  ["ctor":protected]=>
  array(1) {
    [0]=>
    object(SafeLog)#%d (0) {
    }
  }
  ["last":protected]=>
  int(6)
}
