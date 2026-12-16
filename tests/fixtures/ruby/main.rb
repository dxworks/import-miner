require 'json'
require("net/http")
require_relative 'lib/helper'
load "tasks/all.rake"
autoload :Parser, 'acme/parser'
require "acme/#{name}"
Kernel.require 'kernel_way'
params.require 'not_an_import'
# require 'not_an_import'
begin
  require 'optional'
rescue LoadError
end
