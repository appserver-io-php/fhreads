--TEST--
count() agrees with the members after the cycle collector emptied an object at the end of the request
--EXTENSIONS--
session
--FILE--
<?php
/* write() is called after the extension has cleaned up. */
class Handler implements SessionHandlerInterface, SessionIdInterface, SessionUpdateTimestampHandlerInterface {
    public $o;
    public function open($path, $name): bool { return true; }
    public function close(): bool { return true; }
    public function read($id): string|false { return ''; }
    public function write($id, $data): bool {
        fwrite(fopen('php://stdout', 'w'), count($this->o) === count((array) $this->o) ? "same\n" : "different\n");
        return true;
    }
    public function destroy($id): bool { return true; }
    public function gc($max): int|false { return 0; }
    public function create_sid(): string { return 'abc'; }
    public function validateId($id): bool { return true; }
    public function updateTimestamp($id, $data): bool { return true; }
}
ob_start();
$h = new Handler;
$h->o = new Threaded;
$h->o['self'] = $h->o;
session_set_save_handler($h, false);
session_start();
$_SESSION['a'] = 1;
?>
--EXPECT--
same
