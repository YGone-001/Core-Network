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

const OcsTariffPlan = require('../models/ocs-tariff-plan');
restify.serve(router, OcsTariffPlan, {
  prefix: '',
  version: '',
  idProperty: 'plan_id'
});

const OcsSubscriber = require('../models/ocs-subscriber');
restify.serve(router, OcsSubscriber, {
  prefix: '',
  version: '',
  idProperty: 'imsi'
});

const OcsBalance = require('../models/ocs-balance');
restify.serve(router, OcsBalance, {
  prefix: '',
  version: '',
  idProperty: 'imsi'
});

module.exports = router;