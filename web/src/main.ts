import { mount } from 'svelte';
import '$/shared/fonts/fonts.css';
import '$/shared/tokens.css';
import './base.css';
import App from './App.svelte';

mount(App, { target: document.getElementById('app')! });
