const mongoose = require('mongoose');
const Schema = mongoose.Schema;

const TariffSubscriber = new Schema({
  imsi: { $type: String, unique: true, required: true },
  msisdn: String,
  status: { $type: String, default: 'active' },
  plan_id: { $type: String, required: true },
  created_at: Date,
  updated_at: Date
}, { typeKey: '$type', versionKey: false });

module.exports = mongoose.model('TariffSubscriber', TariffSubscriber, 'ocs_subscribers');
