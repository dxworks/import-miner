<?php
namespace App;

use Monolog\Logger;
use Psr\Log\LoggerInterface as Log, \Exception;
use Symfony\Component\{Console\Command, Finder\Finder as F, function Str\u};
use function GuzzleHttp\json_encode;
use const App\LIMIT;
// use Not\An\Import;

require_once __DIR__ . '/vendor/autoload.php';
include 'header.php';
include($computed);

class A { use SomeTrait; function f() { return function () use ($x) {}; } }
