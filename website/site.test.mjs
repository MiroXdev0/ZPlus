import test from "node:test";
import assert from "node:assert/strict";
import { spawn } from "node:child_process";
import { setTimeout as delay } from "node:timers/promises";
const server = spawn(process.execPath,["server.mjs"],{cwd:new URL(".",import.meta.url),env:{...process.env,PORT:"8127"},stdio:"ignore"});
test("site routes and assets load",async (t)=>{t.after(()=>server.kill());await delay(250);for(const path of ["/","/install.html","/docs.html","/ecosystem.html","/styles.css","/app.js","/favicon.svg","/sitemap.xml"]){const response=await fetch(`http://127.0.0.1:8127${path}`);assert.equal(response.status,200,path);assert.ok((await response.text()).length>0,path);}const missing=await fetch("http://127.0.0.1:8127/missing");assert.equal(missing.status,404);});
