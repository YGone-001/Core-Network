const express = require('express');
const router = express.Router();

const restify = require('express-restify-mongoose')

const Subscriber = require('../models/subscriber');
restify.serve(router, Subscriber, {
  prefix: '',
  version: '',
  idProperty: 'imsi'
});

const Profile = require('../models/profile');
restify.serve(router, Profile, {
  prefix: '',
  version: ''
});

const Account = require('../models/account');
restify.serve(router, Account, {
  prefix: '',
  version: '',
  idProperty: 'username'
});

const TariffPlan = require('../models/tariff-plan');
restify.serve(router, TariffPlan, {
  prefix: '',
  version: '',
  idProperty: 'plan_id'
});

const TariffSubscriber = require('../models/tariff-subscriber');
restify.serve(router, TariffSubscriber, {
  prefix: '',
  version: '',
  idProperty: 'imsi'
});

const TariffBalance = require('../models/tariff-balance');
restify.serve(router, TariffBalance, {
  prefix: '',
  version: '',
  idProperty: 'imsi'
});

module.exports = router;