package main

import "fmt"
import (
	"net/http"
	_ "github.com/lib/pq"
	. "github.com/onsi/gomega"
	yaml `gopkg.in/yaml.v3`
	// "not/an/import"
)
import "C"

var s = `
import "not/an/import"
`
