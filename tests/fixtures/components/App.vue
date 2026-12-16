<template><div>import x from 'not-an-import'</div></template>
<script lang="ts">
import type { PropType } from 'vue';
</script>
<script setup lang="ts">
import { ref } from 'vue'
const a = <number>b;
</script>
<style>@import 'not.css';</style>
